# Customer SDK API 手册（入口）

二次开发从分章手册或 [DEV_API.md](./DEV_API.md) 开始。

| 语言 | 入口 |
|------|------|
| **中文** | [api_guide/zh/README.md](./api_guide/zh/README.md) |
| **English** | [api_guide/en/README.md](./api_guide/en/README.md) |

## 最快上手

| 目标 | 打开 |
|------|------|
| 怎么二次开发 | [00_secondary_dev.md](./api_guide/zh/00_secondary_dev.md) |
| 二次开发总览 | [中文](./THEME_SECONDARY_DEV.md) · [English](./THEME_SECONDARY_DEV_EN.md) |
| 屏控 Modbus 设备 | [G01](./api_guide/zh/guides/G01_modbus_rs485_lvgl.md) + 点表 `main/app/app_modbus_map_config.h` |
| 选产品方向 | [G00](./api_guide/zh/guides/G00_directions.md) |
| YC-S3-02 板级 API | [DEV_API.md](./DEV_API.md) |

```c
#include "app_api.h"     /* board_api + app_board_test + RS485/Modbus */
#include "board_api.h"   /* ALS / Zigbee mux / RTC / ETH / 背光 */
```

优先改 `main/`、主题、点表；总线不要在 LVGL 回调里阻塞；设备态走 `hub_model`。
