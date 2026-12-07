# 二次开发入口

本仓是 **YC-S3-02 Hub SDK**（GitHub `main`）。完整地图：[README.md](./README.md)。

| 目标 | 打开 |
|------|------|
| 分章手册（中文） | [api_guide/zh/README.md](./api_guide/zh/README.md) |
| API Guide (English) | [api_guide/en/README.md](./api_guide/en/README.md) |
| 怎么开始改代码 | [00_secondary_dev.md](./api_guide/zh/00_secondary_dev.md) |
| 屏控 Modbus | [G01](./api_guide/zh/guides/G01_modbus_rs485_lvgl.md) + `main/app/app_modbus_map_config.h` |
| 选产品方向 | [G00](./api_guide/zh/guides/G00_directions.md) |
| UART0 RS485 ↔ Zigbee | [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md) |
| 板级函数表 | [DEV_API.md](./DEV_API.md) |
| 主题总览 | [THEME_SECONDARY_DEV.md](./THEME_SECONDARY_DEV.md) |

```c
#include "app_api.h"     /* RS485 / Modbus / 自检 / 共存 + board_api */
#include "board_api.h"   /* ALS / UART mux / RTC / ETH / 背光 */
```

优先改 `main/`、`ui/themes/`、点表；总线不要在 LVGL 回调里阻塞；设备态走 `hub_model`。UART0 上 RS485 与 Zigbee **互斥**。
