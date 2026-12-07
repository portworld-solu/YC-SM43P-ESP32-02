# 0. How do I start secondary development?

This tree is the **YC-S3-02 Hub SDK** (GitHub `main`). It is not first-gen `YC-SM43P-ESP32-S3`, and not gateway branch `product/zb-gw`.

Doc map: [index](../../README.md) · [branches](../../BRANCHES.md) · [pins](../../BOARD_PINOUT.md)

---

## 1. Mental model

The firmware is an **on-screen state machine plus several control channels**:

```text
                    ┌─────────────┐
  Touch / theme UI ►│  hub_model  │◄── MQTT / BLE / custom tasks
                    └──────┬──────┘
                           │ hub_ui_refresh()
                           ▼
                      LVGL UI
                           │
              (optional) bus bridge task
                           ▼
              app_rs485 / app_modbus_* ──► field devices
```

Board constraint: **UART0 is muxed (GT4157) between RS485 and Zigbee** (RS485 default). See [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md) and [chapter 21](./21_als_zigbee_rtc.md).

| You want to change | Edit here | Do not |
|--------------------|-----------|--------|
| Colors / layout | `ui/themes/<theme>/` | Scatter styles across unrelated modules |
| On/off semantics | `hub_model_*` | Invent a parallel state store |
| Bus I/O | `main/app/app_rs485*` / `app_modbus*` | Block UART in LVGL callbacks |
| UART0 route | `board_uart0_claim_rs485` / `claim_zigbee` | Use RS485 and Zigbee on UART0 at once |
| Boot order | `main/main.c` | Break NVS → display → network |
| Board / Wi‑Fi / BT | `components/board_bsp|als|zigbee|rtc|cloud_wifi|bt_ctrl` | Duplicate bring-up |

```c
#include "app_api.h"
#include "hub_model.h"
#include "hub_ui.h"
#include "gui_task.h"
```

---

## 2. Suggested learning path

| Stage | Goal | Doc |
|-------|------|-----|
| Day 0 | Build, flash, icons + touch | [Build](./02_build.md) |
| Day 1 | Theme colors / one toast | [Hub UI](./15_hub.md) |
| Day 2 | Cross-thread labels | [GUI task](./14_gui_task.md) |
| Day 3 | RS485 with mux on 485 | [RS485](./10_gpio_rs485.md) · [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md) |
| Day 4 | Modbus read holding | [Modbus](./11_modbus.md) |
| Day 5 | LVGL button → Modbus write | [G01](./guides/G01_modbus_rs485_lvgl.md) |
| Day 6+ | Fusion, ALS, or Zigbee probe | [G00](./guides/G00_directions.md) · [ch. 21](./21_als_zigbee_rtc.md) |

---

## 3. Three valid approaches

**A — UI / theme only:** `app_ui_theme_select.h` + `ui/themes/<id>/`; callbacks call `hub_model_*` + `hub_ui_refresh()`.

**B — UI + bus bridge (typical):** keep UART0 on RS485 (`board_uart0_claim_rs485()` at boot); edit `app_modbus_map_config.h`; `app_bus_bridge_start()` already runs after `gui_task_init()`. See [G01](./guides/G01_modbus_rs485_lvgl.md).

**C — Multi-channel fusion:** touch, Bemfa MQTT, BLE, and RS485 poll all write `hub_model` then refresh UI. See [control map](./19_control_map.md) and [G00](./guides/G00_directions.md).

---

## 4. Never do this

1. `while`-wait for Modbus / Zigbee UART inside LVGL callbacks  
2. Skip `hub_model` and only paint labels  
3. Call `esp_wifi_init` again / reinvent the display stack  
4. Merge `product/zb-gw` or `product/efc` into `main`  
5. Depend on testbench `ui_testbench_*` / `frame_*`

---

## 5. Next steps

- RS485 devices → [G01](./guides/G01_modbus_rs485_lvgl.md)  
- Switch UART0 to Zigbee → [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)  
- Cloud panel → [G02](./guides/G02_wifi_mqtt_panel.md)  
- Other shapes → [G00](./guides/G00_directions.md)
