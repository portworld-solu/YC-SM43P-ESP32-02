# 2. 环境与编译

- ESP-IDF **5.5.x** · 目标 `esp32s3`
- `idf.py build` / `flash` **必须含 SPIFFS storage**（否则图标空白）
- 板级默认：`config/sdkconfig.board.yc_s3_02.defaults`（不要拿去烧第一代板）

```powershell
git clone -b main --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
cd SM-43P-ESP32-S3-02
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

开箱步骤（截图向）：[user_notes 01 烧录](../../user_notes/SM43P-ESP32/zh/01_Flash程序烧录方式_直接烧录.md)。

RS485 占用 UART0：控制台用 **USB Serial/JTAG**，或 `app_rs485_config_t` 换口。本板 UART0 还与 Zigbee 互斥，见 [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)。

---

[← 概览与分层](./01_overview.md) | [目录](./README.md) | [启动顺序 →](./03_boot.md)
