# 5、How to change parameters

> Status: skeleton · index only; split details into 5-1 / 5-2

---

## 1. Prepare

1. Able to build Customer SDK (or follow vendor change process)  
2. Project root must be `customer_sdk/`  
3. IDF **5.5.x**, target `esp32s3`  
4. Most changes need **rebuild + flash** (except runtime APIs)  

---

## 2. Open the tool / page

1. Open `customer_sdk/` in the editor  
[Screenshot]

2. Prefer `main/` / themes / map; edit BSP only for hardware ports  

---

## 3. Detailed steps (pick a type first)

### 1. Classify the change

| Type | Example | Note / file | How it takes effect |
|------|---------|-------------|---------------------|
| Sensor cal | T/H offset | `5-1` · `main/board/aht20_calib.h` | rebuild + flash |
| UI theme | switch Hub theme | `5-2` · `main/app_ui_theme_select.h` | reconfigure + flash |
| Bus params | RS485 baud / pins | note 7 / `app_rs485_config_t` | rebuild + flash |
| Runtime | backlight % | public API / settings UI | immediate |
| Bus map | slave / register bindings | `app_modbus_map_config.h` / note 7 | rebuild + flash |
| Careful | MQTT UID, backlight GPIO, expander bits | `components/cloud_wifi` / `board_bsp` | rebuild + flash |

### 2. Common compile-time flow

1. Backup the file  
2. Change only documented macros / fields  
3. Build (TODO: publish your exact command, e.g. `idf.py build`)  
4. Flash per note 1 (decide if `storage.bin` needed)  
5. Verify per note 2  

Success criteria: verification passes; pins match `BOARD_PINOUT.md`.

---

## 4. Troubleshooting

### 1. Change has no effect

- Method 1: `idf.py reconfigure`  
- Method 2: `fullclean` then rebuild  

### 2. Unsure if editable

- Use the “Locked” row and appendix A / `THEME_SECONDARY_DEV_EN.md`  

### 3. Device broken after edit

- Restore backup and reflash; or full factory images per note 1  

---

## (Optional) Related repo docs

- `docs/api_guide/en/18_kconfig.md`
- `docs/THEME_SECONDARY_DEV_EN.md`
