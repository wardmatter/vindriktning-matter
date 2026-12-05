idf_component_register(SRCS "app_main.cpp" INCLUDE_DIRS "."
    REQUIRES esp_matter chip nvs_flash esp_driver_uart esp_driver_gpio esp_timer openthread)
target_compile_options(${COMPONENT_LIB} PRIVATE "-DCHIP_HAVE_CONFIG_H")
