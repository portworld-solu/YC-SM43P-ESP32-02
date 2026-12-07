# 附录 A：头文件索引

## 开放层（二次开发优先）

| 功能 | 头文件 |
|------|--------|
| 总入口 | `main/app/app_api.h` |
| 板级总入口 | `main/app/board_api.h` |
| 板级自检（TB 对齐） | `main/app/app_board_test.h` |
| 蜂鸣脉冲 | `main/app/app_beep.h` |
| 共存 | `main/app/app_coexist.h` |
| GPIO_OUT/DE | `main/app/app_gpio_out.h` |
| RS485 | `main/app/app_rs485.h` |
| Modbus | `main/app/app_modbus_rtu.h` |
| 点表 API | `main/app/app_modbus_map.h` |
| 点表配置（客户改） | `main/app/app_modbus_map_config.h` |
| UI↔总线桥接 | `main/app/app_bus_bridge.h` |
| Wi-Fi 工具 | `main/app/app_wifi_util.h` |
| 低功耗 | `main/app/app_low_power.h` |
| GUI 投递 | `main/gui/gui_task.h` |
| 扩展器 | `components/board_bsp/include/board_io_expander.h` |

## 组件公开头（源码可改）

| 功能 | 头文件 |
|------|--------|
| Wi-Fi | `wifi_management.h` |
| MQTT | `wifi_bemfa_client.h` |
| 蓝牙 | `bt_management.h` / `bt_proto.h` |
| 以太网（高层） | `board_eth.h` |
| 以太网（驱动） | `board_ethernet_ch390.h` |
| ALS / 红外 | `board_als.h` |
| Zigbee / UART mux | `board_uart_mux.h` · `board_zigbee.h` |
| RTC | `board_rtc.h` |
| 背光/蜂鸣 | `withthewind_board_lvgl_init.h` |
| Hub 模型 | `hub_model.h` |

完整表：[DEV_API.md](../../DEV_API.md)

---

[← FAQ](./20_faq.md) | [目录](./README.md)

> 权威定义以头文件与源码为准（`components/*/include`、`main/app/*.h`）。本工程组件均为可编辑源码。
