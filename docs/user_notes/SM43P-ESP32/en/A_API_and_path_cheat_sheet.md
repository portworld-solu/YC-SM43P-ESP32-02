# A、API and path cheat sheet

> Status: skeleton · appendix for developers; not the first open-box note

---

## 1. Prepare

1. Project root: `customer_sdk/`  
2. Open peripherals: `#include "app_api.h"`  
3. State machine: `#include "hub_model.h"`  

---

## 2. Open the tool / page (header map)

| Need | Header / path |
|------|----------------|
| Open API entry | `main/app/app_api.h` |
| RS485 | `main/app/app_rs485.h` |
| Modbus | `main/app/app_modbus_rtu.h` |
| Map seed (★ compile-time) | `main/app/app_modbus_map_config.h` |
| Map API / NVS | `main/app/app_modbus_map.h` |
| UI ↔ bus bridge | `main/app/app_bus_bridge.h` |
| Beep | via `app_api` / beep header |
| Coexist | `main/app/app_coexist.h` |
| Hub state | `components/hub_core/include/hub_model.h` |
| Cross-thread GUI | `gui_task.h` |
| T/H calib macros | `main/board/aht20_calib.h` |
| T/H UI offset | `main/hub_ui/features/hub_climate_offset.h` |
| Theme select | `main/app_ui_theme_select.h` |
| Minimal bridge reference | `main/app/examples/app_bus_bridge_example.c` (product uses integrated bridge) |
| Hub UI layout | `main/hub_ui/{core,pages,features,stubs}/` — see `main/STRUCTURE.md` |
| Theme sources | `ui/themes/<id>/` |
| Icons | `spiffs_image/icons/` |

---

## 3. Detailed steps (how to use)

### 1. Update device state (correct)

1. `hub_model_*`  
2. `hub_ui_refresh()` or `gui_task_post_lvgl`  

### 2. Bus I/O (correct)

1. Edit map: `app_modbus_map_config.h` (by room/slot)  
2. UI callback: `hub_model_*` + `app_bus_bridge_notify_widget` (enqueue)  
3. Blocking I/O only inside the bridge task: `app_rs485_*` / `app_modbus_*`  
4. Never block long inside LVGL event callbacks  

### 3. Thread cheat sheet

| Thread | Allowed | Forbidden |
|--------|---------|-----------|
| LVGL / button cb | model, refresh, QueueSend | long modbus/read |
| Bus task | rs485 / modbus | direct `lv_*` |

### 4. Success criteria

- Include paths exist  
- No `ui_testbench_*`  
- No invented private GPIO macros  

---

## 4. Troubleshooting

### 1. Missing link symbols

- Include the matching public header (e.g. `board_io_expander.h`) and rebuild the component  
- Cross-check `A_headers.md`; do not invent undeclared symbols  

### 2. AI invented wrong APIs

- Pin `docs/api_guide/en/AI_CONTEXT.md`  
- Cross-check this appendix and `A_headers.md`  

---

## (Optional) Related repo docs

- `docs/api_guide/en/A_headers.md`
- `docs/api_guide/en/AI_CONTEXT.md`
- `docs/api_guide/en/AI_DEV.md`
