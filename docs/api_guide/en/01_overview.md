# 1. Overview & layers

> **This guide covers secondary development of the Customer SDK.** For “LVGL + Modbus + RS485 device control”, start with:  
> [0. Getting started](./00_secondary_dev.md) → [G01 walkthrough](./guides/G01_modbus_rs485_lvgl.md)

## Layers

| Layer | Path | Notes |
|-------|------|-------|
| Open application | `main/`, `ui/themes/`, `spiffs_image/` | Editable source |
| Open peripheral APIs | `main/app/app_*.h` | RS485, Modbus, beep, coexist, … |
| Bus bridge / map | `main/app/app_bus_bridge*` · `app_modbus_map*` | Built-in; edit `app_modbus_map_config.h` |
| Components (source) | `components/board_bsp|hub_core|cloud_wifi|bt_ctrl` | Board / Hub / Wi-Fi / BT (editable) |

```c
#include "app_api.h"
```

## Doc map

| Need | Entry |
|------|-------|
| How to develop secondarily | [00](./00_secondary_dev.md) |
| Product directions (7 fusions) | [G00](./guides/G00_directions.md) |
| Technical API chapters | 02–20 in this folder |

---

[← README](./README.md) | [Environment & build →](./02_build.md)

> Authoritative definitions: component headers and `main/app/*.h`. All SDK components are editable source.
