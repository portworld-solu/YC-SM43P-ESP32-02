# 18. Kconfig

Common options (`idf.py menuconfig` / `main/Kconfig.projbuild`):

| Option | Meaning |
|--------|---------|
| `APP_FEATURE_MQTT` / `BLE` / `MESH` | Cloud / Bluetooth features |
| `APP_ENABLE_RS485` | Compile RS485 / Modbus APIs |
| `APP_RS485_AUTO_INIT` | Call `app_rs485_init` at boot (default **n**; resolve UART0 conflict first) |
| `APP_RS485_BENCH_MODE` | Bus bring-up: quieter logs, can disable poll |
| `APP_MODBUS_MAP_PERSIST_NVS` | Persist map to NVS (default **n**; prefer `app_modbus_map_config.h`) |
| `HUB_UI_ENGINEER_EDIT` | On-panel room editor for type / MB (debug) |
| `UI_AMBIENT_*` | Idle backlight / ambient mode |
| `APP_HEALTH_MONITOR` | Heap / health monitor |

Board RGB / CH390 / touch pins also live in `main/Kconfig.projbuild` and `config/sdkconfig.board.*.defaults`. See [BOARD_PINOUT.md](../../BOARD_PINOUT.md).

---

[← Health monitor](./17_health.md) | [README](./README.md) | [Control map →](./19_control_map.md)

> Authoritative definitions: component headers and `main/app/*.h`. All SDK components are editable source.
