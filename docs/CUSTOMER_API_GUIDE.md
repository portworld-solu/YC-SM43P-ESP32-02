# Customer SDK API 手册（入口）

> **二次开发请从分章手册开始**（含 Modbus+RS485+LVGL 实战、多技术融合方向、**AI 协作建议**）。

| 语言 | 入口 |
|------|------|
| **中文** | [api_guide/zh/README.md](./api_guide/zh/README.md) |
| **English** | [api_guide/en/README.md](./api_guide/en/README.md) |

## 最快上手

| 目标 | 打开 |
|------|------|
| 人读：怎么二次开发 | [00_secondary_dev.md](./api_guide/zh/00_secondary_dev.md) |
| 二次开发总览 | [中文](./THEME_SECONDARY_DEV.md) · [English](./THEME_SECONDARY_DEV_EN.md) |
| **AI 辅助开发** | [AI_DEV.md](./api_guide/zh/AI_DEV.md) + 置顶 [AI_CONTEXT.md](./api_guide/zh/AI_CONTEXT.md) |
| 屏控 Modbus 设备 | [G01](./api_guide/zh/guides/G01_modbus_rs485_lvgl.md) + 点表 `app_modbus_map_config.h` |
| 选产品方向 | [G00](./api_guide/zh/guides/G00_directions.md) |

## 开放层 API

```c
#include "app_api.h"     /* 含 board_api + app_board_test + RS485/Modbus… */
#include "board_api.h"   /* 仅板级：ALS/Zigbee/RTC/ETH/背光 */
```

**YC-S3-02 完整 API：** [DEV_API.md](./DEV_API.md)（对齐 esp32_s3_frame 测试能力）。

点表（客户常改）：`main/app/app_modbus_map_config.h`。桥接默认已 `app_bus_bridge_start()`。

## 给 AI 的一句话

> 请遵守 `docs/api_guide/zh/AI_CONTEXT.md`：优先改 `main/` / 主题 / 点表；总线勿在 LVGL 回调阻塞；设备态走 `hub_model`。
