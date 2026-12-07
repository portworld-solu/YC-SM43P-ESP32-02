# Agent notes — YC-S3-02 Neutral SDK

This tree is a **standalone** open-source ESP-IDF Hub SDK for **YC-S3-02**.  
Public GitHub: https://github.com/portworld-solu/SM-43P-ESP32-S3-02  
Branches: `main` (this Hub SDK), `product/zb-gw`, `product/efc` — see [docs/BRANCHES.md](docs/BRANCHES.md).  
(Zigbee UART mux, ALS/IR, CH390 CS=GPIO6 / INT@P0.5).

Do **not** push this tree to `YC-SM43P-ESP32-S3` (first-gen board).

Do **not** merge board defaults back into `../customer_sdk/` (old SM43P pins).

Read:

- [docs/ANALYSIS_OPTIMIZATION.md](docs/ANALYSIS_OPTIMIZATION.md)
- [docs/BOARD_YC_S3_02_ADAPT.md](docs/BOARD_YC_S3_02_ADAPT.md)
- [docs/BOARD_PINOUT.md](docs/BOARD_PINOUT.md)
- [main/STRUCTURE.md](main/STRUCTURE.md)

APIs: `#include "app_api.h"` / `board_api.h` — see [docs/DEV_API.md](docs/DEV_API.md).  
Also: `board_als.h`, `board_uart_mux.h`, `board_zigbee.h`, `board_rtc.h`, `board_eth.h`, `app_board_test.h`, `hub_model.h`.

**Rules:** no blocking RS485/Modbus/ALS I2C inside LVGL callbacks; UART0 RS485↔Zigbee mutually exclusive (`app_rs485_set_suspended` on mux change).
