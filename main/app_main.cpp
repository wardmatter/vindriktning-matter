#include <atomic>
#include <cstdint>
#include <cstdio>
#include <initializer_list>

#include <driver/gpio.h>
#include <driver/uart.h>
#include <esp_log.h>
#include <esp_check.h>
#include <esp_matter.h>
#include <data_model_provider/esp_matter_data_model_provider.h>
#include <esp_openthread.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <nvs_flash.h>
#include <app/server/Server.h>
#include <app/server/CommissioningWindowManager.h>
#include <app/clusters/air-quality-server/AirQualityCluster.h>
#include <platform/CHIPDeviceLayer.h>
#include <platform/ESP32/OpenthreadLauncher.h>
#include <setup_payload/OnboardingCodesUtil.h>

#include "pm1006.h"

namespace {
using namespace esp_matter;
namespace clusters = chip::app::Clusters;
namespace events = chip::DeviceLayer::DeviceEventType;
namespace pm25 = cluster::pm25_concentration_measurement;
namespace pm25Matter = clusters::Pm25ConcentrationMeasurement;

constexpr char kTag[] = "vindriktning";
constexpr uart_port_t kSensorUart = UART_NUM_1;
constexpr gpio_num_t kBootButton = GPIO_NUM_9;
constexpr gpio_num_t kStatusLed = GPIO_NUM_15;
constexpr int kUnknownReading = -1;
constexpr int64_t kStaleUs = 60LL * 1000000;
constexpr int64_t kReportIntervalUs = 5LL * 1000000;
constexpr int64_t kResetHoldUs = 5LL * 1000000;
uint16_t sensorEndpoint;
std::atomic<bool> identifying{false};

esp_err_t identify(identification::callback_type_t type, uint16_t, uint8_t, uint8_t, void *) {
    if (type == identification::START) {
        identifying.store(true);
    } else if (type == identification::STOP) {
        identifying.store(false);
    }
    return ESP_OK;
}

void matterEvent(const chip::DeviceLayer::ChipDeviceEvent *event, intptr_t) {
    switch (event->Type) {
    case events::kCommissioningComplete:
        ESP_LOGI(kTag, "Matter commissioning complete");
        break;
    case events::kThreadConnectivityChange:
        ESP_LOGI(kTag, "Thread connectivity changed");
        break;
    case events::kFabricRemoved: {
        if (chip::Server::GetInstance().GetFabricTable().FabricCount() == 0) {
            auto &manager = chip::Server::GetInstance().GetCommissioningWindowManager();
            if (!manager.IsCommissioningWindowOpen()) {
                const CHIP_ERROR err = manager.OpenBasicCommissioningWindow(
                    chip::System::Clock::Seconds16(300), chip::CommissioningWindowAdvertisement::kDnssdOnly);
                if (err != CHIP_NO_ERROR) {
                    ESP_LOGE(kTag, "Could not reopen commissioning window: %" CHIP_ERROR_FORMAT, err.Format());
                }
            }
        }
        break;
    }
    default:
        break;
    }
}

esp_err_t createSensor(node_t *node) {
    endpoint::air_quality_sensor::config_t sensorConfig;
    auto *endpoint = endpoint::air_quality_sensor::create(node, &sensorConfig, ENDPOINT_FLAG_NONE, nullptr);
    ESP_RETURN_ON_FALSE(endpoint, ESP_FAIL, kTag, "Air quality endpoint creation failed");
    sensorEndpoint = endpoint::get_id(endpoint);

    auto *airCluster = cluster::get(endpoint, clusters::AirQuality::Id);
    ESP_RETURN_ON_FALSE(airCluster, ESP_FAIL, kTag, "Air quality cluster missing");
    ESP_RETURN_ON_ERROR(cluster::air_quality::feature::fair::add(airCluster), kTag, "Fair feature creation failed");

    pm25::config_t config;
    config.measurement_medium = static_cast<uint8_t>(pm25Matter::MeasurementMediumEnum::kAir);
    config.feature_flags = pm25::feature::numeric_measurement::get_id();
    auto &numeric = config.features.numeric_measurement;
    numeric.min_measured_value = 0.0f;
    numeric.measurement_unit = static_cast<uint8_t>(pm25Matter::MeasurementUnitEnum::kUgm3);
    auto *pmCluster = pm25::create(endpoint, &config, CLUSTER_FLAG_SERVER);
    ESP_RETURN_ON_FALSE(pmCluster && attribute::get(pmCluster, pm25Matter::Attributes::MeasuredValue::Id),
                        ESP_FAIL, kTag, "Numeric PM2.5 cluster creation failed");
    return ESP_OK;
}

// This is a PM2.5-only category using IKEA's boundaries, not a regulatory AQI.
clusters::AirQuality::AirQualityEnum qualityFor(int reading) {
    using Quality = clusters::AirQuality::AirQualityEnum;
    if (reading == kUnknownReading) {
        return Quality::kUnknown;
    }
    if (reading <= 35) {
        return Quality::kGood;
    }
    if (reading <= 85) {
        return Quality::kFair;
    }
    return Quality::kPoor;
}

esp_err_t publishReading(int reading) {
    nullable<float> concentration;
    if (reading != kUnknownReading) {
        concentration = static_cast<float>(reading);
    }
    auto value = esp_matter_nullable_float(concentration);
    lock::ScopedChipStackLock stackLock(portMAX_DELAY);
    // AirQuality is served by a registered CHIP cluster with its own attribute state.
    auto *airQuality = static_cast<clusters::AirQualityCluster *>(
        data_model::provider::get_instance().registry().Get({sensorEndpoint, clusters::AirQuality::Id}));
    ESP_RETURN_ON_FALSE(airQuality, ESP_ERR_INVALID_STATE, kTag, "Air quality server unavailable");
    ESP_RETURN_ON_ERROR(attribute::update(sensorEndpoint, pm25Matter::Id,
        pm25Matter::Attributes::MeasuredValue::Id, &value), kTag, "PM2.5 update failed");
    ESP_RETURN_ON_FALSE(airQuality->SetAirQuality(qualityFor(reading)) ==
        chip::Protocols::InteractionModel::Status::Success, ESP_FAIL, kTag, "Air quality update failed");
    return ESP_OK;
}

void sensorTask(void *) {
    Pm1006 parser;
    uint8_t bytes[128];
    int latest = kUnknownReading;
    int published = kUnknownReading;
    int64_t lastReading = 0;
    int64_t nextPublish = 0;
    int64_t buttonPressedAt = -1;
    for (;;) {
        const int received = uart_read_bytes(kSensorUart, bytes, sizeof(bytes), pdMS_TO_TICKS(50));
        for (int i = 0; i < received; ++i) {
            uint16_t value;
            if (parser.push(bytes[i], value)) {
                if (latest != value) {
                    ESP_LOGI(kTag, "PM2.5 = %u ug/m3", static_cast<unsigned>(value));
                }
                latest = value;
                lastReading = esp_timer_get_time();
            }
        }
        const int64_t now = esp_timer_get_time();
        if (latest != kUnknownReading && now - lastReading >= kStaleUs) {
            ESP_LOGW(kTag, "No valid PM1006 data for 60 seconds");
            latest = kUnknownReading;
        }
        if (latest != published && now >= nextPublish) {
            nextPublish = now + kReportIntervalUs;
            if (publishReading(latest) == ESP_OK) {
                published = latest;
            }
        }

        // The XIAO user LED is active low. Identify never touches IKEA's LEDs.
        gpio_set_level(kStatusLed, identifying.load() ? (now / 250000) % 2 : 1);
        if (gpio_get_level(kBootButton) == 0) {
            if (buttonPressedAt < 0) {
                buttonPressedAt = now;
            } else if (now - buttonPressedAt >= kResetHoldUs) {
                ESP_LOGI(kTag, "BOOT held for 5 seconds: factory reset");
                factory_reset();
                buttonPressedAt = now;
            }
        } else {
            buttonPressedAt = -1;
        }
    }
}
} // namespace

extern "C" void app_main() {
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    // XIAO-specific RF switch: enable it and select the on-board antenna.
    for (gpio_num_t pin : {GPIO_NUM_3, GPIO_NUM_14, kStatusLed}) {
        ESP_ERROR_CHECK(gpio_reset_pin(pin));
        ESP_ERROR_CHECK(gpio_set_level(pin, pin == kStatusLed ? 1 : 0));
        ESP_ERROR_CHECK(gpio_set_direction(pin, GPIO_MODE_OUTPUT));
    }
    ESP_ERROR_CHECK(gpio_set_direction(kBootButton, GPIO_MODE_INPUT));
    ESP_ERROR_CHECK(gpio_pullup_en(kBootButton));

    const uart_config_t uartConfig = {
        .baud_rate = 9600,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .rx_flow_ctrl_thresh = 0,
        .source_clk = UART_SCLK_DEFAULT,
        .flags = {},
    };
    ESP_ERROR_CHECK(uart_driver_install(kSensorUart, 1024, 0, 0, nullptr, 0));
    ESP_ERROR_CHECK(uart_param_config(kSensorUart, &uartConfig));
    ESP_ERROR_CHECK(uart_set_pin(kSensorUart, UART_PIN_NO_CHANGE,
        CONFIG_VINDRIKTNING_UART_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));

    node::config_t nodeConfig;
    snprintf(nodeConfig.root_node.basic_information.node_label,
             sizeof(nodeConfig.root_node.basic_information.node_label), "VINDRIKTNING");
    auto *node = node::create(&nodeConfig, nullptr, identify);
    ESP_ERROR_CHECK(node ? ESP_OK : ESP_FAIL);
    ESP_ERROR_CHECK(createSensor(node));

    esp_openthread_platform_config_t threadConfig{};
    threadConfig.radio_config.radio_mode = RADIO_MODE_NATIVE;
    threadConfig.host_config.host_connection_mode = HOST_CONNECTION_MODE_NONE;
    threadConfig.port_config.storage_partition_name = "nvs";
    threadConfig.port_config.netif_queue_size = 10;
    threadConfig.port_config.task_queue_size = 10;
    set_openthread_platform_config(&threadConfig);
    ESP_ERROR_CHECK(esp_matter::start(matterEvent));
    PrintOnboardingCodes(chip::RendezvousInformationFlags(chip::RendezvousInformationFlag::kBLE));
    ESP_LOGI(kTag, "Matter over Thread ready; PM1006 RX is GPIO%d", CONFIG_VINDRIKTNING_UART_RX_GPIO);
    ESP_ERROR_CHECK(xTaskCreate(sensorTask, "pm1006", 6144, nullptr, 5, nullptr) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
