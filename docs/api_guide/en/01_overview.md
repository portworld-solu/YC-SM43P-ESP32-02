# 1. Overview & layers

This repo is the **YC-S3-02** open Hub SDK (ALS/IR, UART0 mux, CH390 CS/INT swap vs first-gen).  
For panel + Modbus start at [00](./00_secondary_dev.md) → [G01](./guides/G01_modbus_rs485_lvgl.md).

## Layers

| Layer | Path | Notes |
|-------|------|-------|
| Open application | `main/`, `ui/themes/`, `spiffs_image/` | Editable source |
| Open peripheral APIs | `main/app/app_*.h` | RS485, Modbus, beep, coexist, board test |
| Bus bridge / map | `app_bus_bridge*` · `app_modbus_map*` | Built-in; edit `app_modbus_map_config.h` |
| This board | `board_bsp` · `board_als` · `board_zigbee` · `board_rtc` | Display / ALS / UART mux / RTC |
| Cloud / BT | `cloud_wifi` · `bt_ctrl` · `hub_core` | Wi‑Fi, MQTT, Hub model |

```c
#include "app_api.h"
#include "board_api.h"
```

## Doc map

| Need | Entry |
|------|-------|
| Repo index | [docs/README.md](../../README.md) |
| How to start | [00](./00_secondary_dev.md) |
| Product directions | [G00](./guides/G00_directions.md) |
| ALS / Zigbee on this board | [21](./21_als_zigbee_rtc.md) |
| API table | [DEV_API.md](../../DEV_API.md) |
| Technical chapters | 02–20 in this folder |

---

[← README](./README.md) | [Environment & build →](./02_build.md)
