# XIAO ESP32-C6 VINDRIKTNING · Matter over Thread

[用 ESP Launchpad 刷机](https://espressif.github.io/esp-launchpad/?app=VINDRIKTNING_XIAO_C6&flashConfigURL=https%3A%2F%2Fwardmatter.github.io%2Fvindriktning-matter%2Flaunchpad.toml) · [下载已发布固件](https://github.com/wardmatter/vindriktning-matter/releases)

在桌面版 Chrome 或 Edge 中打开 ESP Launchpad，用 USB 连接 XIAO ESP32-C6，点击连接并选择串口，然后烧录 `VINDRIKTNING_XIAO_C6`。整片烧录会覆盖旧固件和配对数据。首版为开发预发布。

原生 ESP-IDF 工程。使用 ESP-IDF **v6.1.1**、ESP-Matter **release/v1.6.1** 和该分支固定的 connectedhomeip。完整提交号记录在 `versions.json`。版本核实日期为 2026-12-05。ESP-Matter 本分支的 README 仍推荐 IDF v6.0.2，本工程按要求使用最新正式版 v6.1.1，并单独记录实际编译结果。

## 接线

沿用用户确认的 XIAO C6 三线直连方案。

| IKEA 焊点 | XIAO ESP32-C6 |
| --- | --- |
| +5V | 5V / VBUS |
| GND | GND |
| REST | D7 / GPIO17，UART RX。信号电平见下文。 |

你测得的 REST 对地电压为 5 V。乐鑫数据手册给出的 GPIO 高电平输入上限是 VDD + 0.3 V，3.3 V 供电时为 3.6 V。直连方案沿用你提供的板级信息，实际电平兼容性尚未验证。固件接收脚固定为 D7，兼容在 REST 与 D7 之间加电平转换的接法。[ESP32-C6 数据手册，第 5.4 节](https://documentation.espressif.com/esp32-c6_datasheet_en.pdf)

原板继续轮询 PM1006 并控制风扇和原装红橙绿指示灯。固件配置 XIAO 的 GPIO3、GPIO14 为低电平以启用板载天线。通过 XIAO USB 接电脑烧录时，先断开 IKEA 到 XIAO 的 +5V 导线。

## 设备行为

- 标准 Matter Air Quality Sensor 端点（0x002C），含数字 PM2.5 浓度（0x042A），单位 µg/m³。
- UART 为 9600、8N1，只接收。验证 20 字节帧的帧头和校验和，读取第 5、6 字节（从 0 开始）的 PM2.5。
- 浓度发生变化时更新，最快每 5 秒一次。首次读数前或连续 60 秒无有效帧时，PM2.5 为未知值。
- AirQuality 分类采用 IKEA 的 PM2.5 边界，0–35 为 Good，36–85 为 Fair，86 及以上为 Poor。该分类基于 PM2.5，不表示综合污染物或法规 AQI。
- BLE 用于首次配对，运行通信使用 Thread。网络凭据由 Matter 配对控制器下发。
- 配对使用开发测试凭据。启动日志打印二维码载荷和手动配对码。须有可用的 Thread 边界路由器及能下发该网络凭据的 Matter 控制器。
- 运行期间长按 XIAO BOOT 键 5 秒恢复出厂设置并清除配对。Matter Identify 会闪烁 XIAO 的板载用户灯。
- 4 MB 闪存使用单个应用分区，更新通过 USB 烧录。

## 准备 SDK

安装 Git、Python 3.10+、CMake、Ninja，并按 Espressif 的主机开发依赖说明准备系统。将 SDK 放到自己选择的目录，例如 `sdk`。

```sh
mkdir -p sdk
cd sdk
git clone --depth 1 --branch v6.1.1 --recursive --shallow-submodules https://github.com/espressif/esp-idf.git esp-idf
cd esp-idf
./install.sh esp32c6
. ./export.sh
cd ..
git clone --depth 1 --branch release/v1.6.1 https://github.com/espressif/esp-matter.git esp-matter
cd esp-matter
git fetch --depth 1 origin ce699aebe332df35bda1c656aa9f8d3c65d940d8
git checkout ce699aebe332df35bda1c656aa9f8d3c65d940d8
git submodule update --init --depth 1
cd connectedhomeip/connectedhomeip
# macOS 使用 darwin，Linux 使用 linux。
./scripts/checkout_submodules.py --platform esp32 darwin --shallow
cd ../..
./install.sh --no-host-tool
. ./export.sh
```

`ESP_MATTER_PATH` 必须指向这一版 esp-matter。`install.sh` 为构建准备 GN 和 Matter Python 依赖。若环境已装好 GN，可按官方开发指南复用已有环境。

## 编译和烧录

在 Releases 下载 `vindriktning-xiao-esp32c6.bin` 和 `SHA256SUMS`。使用 esptool 5.x，将串口名替换为 XIAO 的实际设备名。整片写入会覆盖原固件和配对数据。

```sh
python -m esptool --chip esp32c6 --port /dev/cu.usbmodemXXXX write-flash 0x0 vindriktning-xiao-esp32c6.bin
```

### 从源码构建

在已加载两个 SDK 环境的终端进入本工程。

```sh
idf.py build
idf.py -p /dev/cu.usbmodemXXXX flash monitor
```

将串口名替换成 XIAO 实际设备名。控制台走 XIAO 原生 USB Serial/JTAG，波特率 115200。若 USB 设备未枚举，按住 BOOT 再按一下 RESET，松开 BOOT 后重新选择端口。

首次从旧 Arduino 固件迁移时，先执行一次 `idf.py -p /dev/cu.usbmodemXXXX erase-flash`，再烧录。它会删除旧固件、配对和网络凭据。

也可以设置 `IDF_PATH`、`ESP_MATTER_PATH` 后运行 `bash scripts/build.sh`。工程固定目标为 `esp32c6`，无需选择通用 DevKit 板型。GPIO17 可以在 `idf.py menuconfig` 的 VINDRIKTNING 菜单调整。

## 自动构建

[GitHub Actions](https://github.com/wardmatter/vindriktning-matter/actions/workflows/firmware.yml) 在推送到 `main`、推送 `v*` 标签或创建 PR 时编译。CI 使用固定版本的 ESP-IDF 容器、ESP-Matter、connectedhomeip 和 GN，ESP-IDF Component Manager 按 `dependencies.lock` 安装组件。`main` 构建成功后会更新 Launchpad 使用的 GitHub Pages 固件。Releases 中的版本保留各自的固定镜像和校验值。

## 验证状态

已用 ESP-IDF v6.1.1 构建，并校验 ESP32-C6 镜像、分区和 Thread 配置。PM1006 解析器通过了有效帧、零浓度、错误校验和以及截断后恢复检查。整片镜像的 SHA-256 见 `versions.json`。待接板验证 UART 实际读数、Thread 配对及重启后重连。

## 来源

- [ESP-IDF v6.1.1](https://github.com/espressif/esp-idf/releases/tag/v6.1.1)
- [ESP-Matter 1.6.1 分支与版本配对说明](https://github.com/espressif/esp-matter/tree/release/v1.6.1)
- [Espressif SDK 开发指南](https://docs.espressif.com/projects/esp-matter/en/latest/esp32c6/developing.html)
- [Seeed XIAO ESP32-C6 天线与引脚](https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/)
- [PM1006 协议](https://cdn-learn.adafruit.com/assets/assets/000/122/217/original/PM1006_LED_PARTICLE_SENSOR_MODULE_SPECIFICATIONS-1.pdf)
