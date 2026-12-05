"""Create and check the full-flash image and ESP Launchpad configuration."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
from urllib.parse import urlsplit


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("output_dir", type=Path)
    parser.add_argument("site_url")
    args = parser.parse_args()

    site_url = args.site_url.rstrip("/") + "/"
    if urlsplit(site_url).scheme != "https":
        parser.error("site_url must use HTTPS")
    build = args.build_dir
    output = args.output_dir
    output.mkdir(parents=True, exist_ok=True)
    versions = json.loads((Path(__file__).resolve().parents[1] / "versions.json").read_text())
    version = versions["firmware_version"]
    rx_pin = versions["hardware"]["uart_rx_pin"]
    rx_gpio = versions["hardware"]["uart_rx_gpio"]
    sdkconfig = (build / "config" / "sdkconfig.h").read_text().splitlines()
    if f"#define CONFIG_VINDRIKTNING_UART_RX_GPIO {rx_gpio}" not in sdkconfig:
        raise ValueError(f"Expected the default UART RX on {rx_pin} / GPIO{rx_gpio}")
    flasher = json.loads((build / "flasher_args.json").read_text())
    if (flasher["extra_esptool_args"]["chip"], flasher["flash_settings"]["flash_size"]) != ("esp32c6", "4MB"):
        raise ValueError("Expected an ESP32-C6 build configured for 4 MB flash")
    if int(flasher["bootloader"]["offset"], 0) != 0:
        raise ValueError("Expected a bootloader at 0x0")

    name = "vindriktning-xiao-esp32c6.bin"
    binary = output / name
    app_binary = build / flasher["app"]["file"]
    if int(flasher["app"]["offset"], 0) != 0x20000:
        raise ValueError("Expected the application partition at 0x20000")
    esptool = [sys.executable, "-m", "esptool", "--chip", "esp32c6"]
    flash_parts = [
        item for offset, filename in flasher["flash_files"].items()
        for item in (offset, str(build / filename))
    ]
    subprocess.run(esptool + ["merge-bin", "-o", str(binary), *flasher["write_flash_args"],
                              "--pad-to-size", "4MB", *flash_parts], check=True)
    image = binary.read_bytes()
    if len(image) != 4 * 1024 * 1024:
        raise ValueError("Expected a 4 MB merged firmware image")
    for part in ("partition-table", "app"):
        spec = flasher[part]
        data = (build / spec["file"]).read_bytes()
        offset = int(spec["offset"], 0)
        if image[offset:offset + len(data)] != data:
            raise ValueError(f"Incorrect data at {part} offset {offset:#x}")
    for image_path in (binary, app_binary):
        info = subprocess.check_output(esptool + ["image-info", str(image_path)], text=True)
        if "Chip ID: 13 (ESP32-C6)" not in info or info.count("(valid)") != 2:
            raise ValueError(f"Invalid ESP32-C6 firmware image: {image_path}")
        if image_path != binary and f"App version: {version}" not in info.splitlines():
            raise ValueError(f"Expected firmware version {version}: {image_path}")
    app_name = "vindriktning-xiao-esp32c6-app.bin"
    shutil.copyfile(app_binary, output / app_name)
    (output / "SHA256SUMS").write_text(
        f"{hashlib.sha256(image).hexdigest()}  {name}\n"
        f"{hashlib.sha256(app_binary.read_bytes()).hexdigest()}  {app_name}\n"
    )

    (output / "launchpad.toml").write_text(
        f'esp_toml_version = 1.0\nfirmware_images_url = "{site_url}"\n'
        'supported_apps = ["VINDRIKTNING_XIAO_C6"]\n\n'
        '[VINDRIKTNING_XIAO_C6]\n'
        'description = "IKEA VINDRIKTNING PM2.5 sensor with Matter over Thread. '
        f'For Seeed XIAO ESP32-C6, v{version}. Connect REST to {rx_pin} / GPIO{rx_gpio}. '
        'Full flash replaces existing firmware and pairing data."\n'
        'chipsets = ["ESP32-C6"]\n'
        f'image.esp32-c6 = "{name}"\n'
        'offset = "0x0"\n'
        'console_baudrate = 115200\n',
        encoding="utf-8",
    )


if __name__ == "__main__":
    main()
