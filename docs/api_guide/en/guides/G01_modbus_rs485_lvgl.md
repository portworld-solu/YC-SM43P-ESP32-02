# G01. Walkthrough: Modbus + RS485 + LVGL device control

> **Goal:** Use the touch UI on this SDK to control Modbus slaves on RS485 (lights, curtains, relays, …).  
> **Audience:** You can already `idf.py flash`, but are unsure where button-press code should go.

---

## 1. Data flow (understand before coding)

```text
┌──────────────┐     ① mutate model   ┌────────────┐
│ LVGL button  │ ───────────────────► │ hub_model  │
└──────┬───────┘                      └─────┬──────┘
       │ ② enqueue (non-blocking)           │ ③ hub_ui_refresh()
       ▼                                    ▼
┌──────────────┐                      ┌────────────┐
│ FreeRTOS q   │                      │  UI paint  │
└──────┬───────┘                      └────────────┘
       │ ④ worker dequeues
       ▼
┌──────────────┐  ⑤ DE+UART    ┌────────────┐
│ app_modbus_* │ ────────────► │ RS485 slave│
└──────┬───────┘               └────────────┘
       │ ⑥ success / fail
       ▼
  app_beep / update_hub_health / (optional) MQTT sync
```

**Critical:** steps ①② on the LVGL thread are “mutate model + enqueue” only; step ⑤ must run in a dedicated task.

---

## 2. Hardware and Kconfig

### 2.1 Default pins (WithTheWind-validated)

| Signal | Default |
|--------|---------|
| UART | UART0 |
| TX / RX | GPIO43 / GPIO44 |
| DE/RE | Expander GPIO_OUT (high = transmit) |
| Baud | 115200 8N1 |

Confirm with your hardware vendor before production; override via `app_rs485_config_t`.

### 2.2 Console conflict

If `CONFIG_ESP_CONSOLE_UART_NUM=0`, UART0 fights RS485. Choose one:

1. menuconfig → console = **USB Serial/JTAG** (recommended)  
2. Or set `app_rs485_config_t` to `UART_NUM_1` + other TX/RX pins  

### 2.3 menuconfig

```
Secondary-dev peripherals
  [*] APP_ENABLE_RS485
  [ ] APP_RS485_AUTO_INIT     ← keep off until UART conflict is resolved
```

---

## 3. Implementation steps

### Step A — Prove the bus without UI

After display init in `app_main`, temporarily:

```c
#include "app_api.h"

app_rs485_init(NULL);
uint16_t reg = 0;
esp_err_t e = app_modbus_read_holding(0x01, 0x0000, 1, &reg, 1, 800);
ESP_LOGI("demo", "modbus read: %s val=%u", esp_err_to_name(e), reg);
```

Only wire UI after this succeeds. Failures: DE polarity, A/B wiring, slave address, baud, console conflict.

### Step B — Use the integrated map + bridge (recommended)

The product already includes:

| File | Role |
|------|------|
| `main/app/app_modbus_map_config.h` | ★ Edit: room/slot → slave/addr/encode |
| `main/app/app_modbus_map.c` | encode / apply_reg |
| `main/app/app_bus_bridge.c` | write queue + periodic poll |
| `main/main.c` | `app_bus_bridge_start()` after `gui_task_init()` |
| `hub_room_ui.c` | ends callbacks with `app_bus_bridge_notify_widget(room, slot)` |

**Usually you only edit the map and flash** — no need to copy the example.

#### One map row (from config)

```c
{
    .enabled = true,
    .room = 0, .slot = 0,
    .type = HUB_W_ONOFF,
    .slave = 1,
    .wr_addr = 0x0000, .rd_addr = 0x0000,
    .poll = true,
    .encode = APP_MB_ENC_ONOFF,
    .on_val = 1, .off_val = 0,
    .scale_num = 1, .scale_den = 1, .offset = 0,
},
```

- `APP_MB_ENC_ONOFF`: `w->on` ↔ `on_val` / `off_val`  
- `APP_MB_ENC_LEVEL`: `reg = level * num / den + offset` (dimmers / curtains)  
- `poll = true`: background FC03 → `app_modbus_map_apply_reg` → `hub_ui_refresh`  

#### Callback side (already wired; copy for custom themes)

```c
hub_model_toggle_widget(room, slot);
hub_ui_refresh();
app_beep_click_if_enabled();
(void)app_bus_bridge_notify_widget(room, slot); /* no-op if unbound */
```

**Do not** call `app_modbus_write_single` from an LVGL callback.

#### Bypass one write

```c
app_bus_bridge_post_write(1, 0x0000, 1);
```

#### Poll cadence

```c
app_bus_bridge_set_poll_ms(2000);
app_bus_bridge_set_poll_enable(true);
```

Minimal reference (no map, no poll): `main/app/examples/app_bus_bridge_example.c`.

### Step C — Optional MQTT fusion

After a successful local write you may sync to the cloud; cloud-originated commands must call the same `notify_widget` or `post_write` so phone / panel / bus stay consistent.

---

## 4. Example register map (replace with your device manual)

| Hub widget | room,slot | Slave | FC | Addr | Meaning |
|------------|-----------|-------|----|------|---------|
| Living light ONOFF | 0,0 | 1 | 06/03 | 0x0000 | 0=off 1=on |
| Dimmer | 0,1 | 1 | 06/03 | 0x0001 | 0–100 |
| Curtain | 1,0 | 2 | 06/03 | 0x0010 | 0–100% |

Editable table: `main/app/app_modbus_map_config.h`.

---

## 5. Acceptance checklist

- [ ] `read_holding` succeeds with no UI  
- [ ] Touch toggle produces a visible write on scope / slave  
- [ ] Touch stays smooth (bus I/O off the LVGL thread)  
- [ ] Unplugging the bus shows toast / lower protocol health  
- [ ] (Optional) Phone MQTT matches panel state  

---

## 6. API quick reference

| Need | API |
|------|-----|
| Init bus | `app_rs485_init` |
| Write register | `app_modbus_write_single` (bus task only) |
| Read register | `app_modbus_read_holding` (bus task only) |
| Map config | `app_modbus_map_config.h` |
| UI → bus | `app_bus_bridge_notify_widget` / `post_write` |
| Panel device state | `hub_model_toggle_widget` / `set_widget_level` |
| Refresh UI | `hub_ui_refresh` or `gui_task_post_lvgl` |
| Beep feedback | `app_beep_pulse` / `click_if_enabled` |
| Protocol slot | `app_rs485_update_hub_health` |

Details: [RS485](../10_gpio_rs485.md) · [Modbus](../11_modbus.md) · [Hub](../15_hub.md) · [gui_task](../14_gui_task.md)

Map: `main/app/app_modbus_map_config.h` · Bridge: `main/app/app_bus_bridge.c` (started by default)
