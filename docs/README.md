# Documentation

Customer docs for the YC-S3-02 **LVGL 9 EFC / GIF demo** (GitHub branch `product/efc`).

Start at the repo [README.md](../README.md) and [BRANCH.md](../BRANCH.md).

| Doc | Description |
|-----|-------------|
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | YC-S3-02 pins |
| [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md) | vs first-gen SM43P |

This tree does **not** run Hub UI. Flash the **storage** partition so `spiffs_image/efc` and `spiffs_image/gif` are on the device.

Hub SDK is branch **`main`**. Zigbee gateway is **`product/zb-gw`**. Do not merge this branch into `main`.
