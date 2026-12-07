# 18. Kconfig

常用项（`idf.py menuconfig` / `main/Kconfig.projbuild`）：

| 项 | 说明 |
|----|------|
| `APP_FEATURE_MQTT` / `BLE` / `MESH` | 云 / 蓝牙功能开关 |
| `APP_ENABLE_RS485` | 编译 RS485 / Modbus API |
| `APP_RS485_AUTO_INIT` | 启动时 `app_rs485_init`（默认 n；先解决 UART0 冲突再开） |
| `APP_RS485_BENCH_MODE` | 总线点亮调试：安静日志、可关 poll |
| `APP_MODBUS_MAP_PERSIST_NVS` | 点表是否写入 NVS（默认 n；以 `app_modbus_map_config.h` 为准） |
| `HUB_UI_ENGINEER_EDIT` | 屏上房间编辑改类型 / MB（调试用） |
| `UI_AMBIENT_*` | 待机背光 |
| `APP_HEALTH_MONITOR` | 堆监控 |

板级 RGB / CH390 / 触摸引脚也在 `main/Kconfig.projbuild` 与 `config/sdkconfig.board.*.defaults`。对照 [BOARD_PINOUT.md](../../BOARD_PINOUT.md)。

---

[← 健康监控](./17_health.md) | [目录](./README.md) | [控制通路 →](./19_control_map.md)

> 权威定义以头文件与源码为准（`components/*/include`、`main/app/*.h`）。本工程组件均为可编辑源码。
