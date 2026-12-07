# 7. Control devices over RS485

> Status: follow-along · editable point table + write + status poll

---

## Prep

1. Finish notes 1, 2, 4 (board OK, RS485 wired)  
2. Know slave address, baud, register map  
3. menuconfig: `APP_ENABLE_RS485` on; console must not fight UART0  
4. `#include "app_api.h"`  

---

## Where to edit

1. Hardware: A/B/GND  
2. **Point table (main edit):** `main/app/app_modbus_map_config.h`  
3. Bridge (integrated): `main/app/app_bus_bridge.c` — started from `main.c`  
4. Room UI hooks: `hub_room_ui.c` → `app_bus_bridge_notify_widget`  

---

## Steps

### 1. Bind rooms / widgets

Each row in `app_modbus_map_config.h` maps `(room, slot)` → slave, wr/rd addr, encode (`ONOFF` or `LEVEL`), optional `poll`.

Rebuild after edits.

### 2. Write from UI

Touch → `hub_model_*` → `hub_ui_refresh()` → `app_bus_bridge_notify_widget(room, slot)` (queue only).

### 3. Status readback

Rows with `poll = true` are FC03-polled (~2 s). Decode updates `hub_model` and refreshes UI via `gui_task_post_lvgl`.

Tune: `app_bus_bridge_set_poll_ms` / `set_poll_enable`.

### 4. Bypass write

```c
app_bus_bridge_post_write(1, 0x0000, 1);
```

---

## Troubleshooting

| Symptom | Check |
|---------|--------|
| No reply | DE, A/B, termination, slave, baud, map addresses |
| Garbled / crash after init | UART0 vs console |
| Touch jank | Never call `app_modbus_*` in LVGL callbacks |
| Tap does nothing on bus | No enabled map row for that `(room,slot)` |

---

## Related

- `docs/api_guide/zh/guides/G01_modbus_rs485_lvgl.md`
- `main/app/app_modbus_map_config.h`
