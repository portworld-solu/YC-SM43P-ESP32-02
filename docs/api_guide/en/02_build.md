# 2. Environment & build

- ESP-IDF **5.5.x** · target `esp32s3`
- `idf.py build` / `flash` **must include the SPIFFS storage partition** (or icons stay blank)
- Board overlay: `config/sdkconfig.board.yc_s3_02.defaults` (do not flash this on first-gen SM43P)

```powershell
git clone -b main --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
cd SM-43P-ESP32-S3-02
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

Field SOP: [user_notes 01](../../user_notes/SM43P-ESP32/en/01_Flash_programming_method_direct.md).

RS485 uses UART0: set the console to **USB Serial/JTAG**, or override pins via `app_rs485_config_t`. On this board UART0 is also exclusive with Zigbee — [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md).

---

[← Overview](./01_overview.md) | [README](./README.md) | [Boot order →](./03_boot.md)
