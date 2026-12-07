# 1. 概览与分层

本仓是 **YC-S3-02** 开源 Hub SDK（相对第一代增加 ALS/IR、UART0 mux、CH390 CS/INT 对调）。  
屏控 Modbus：先读 [00](./00_secondary_dev.md) → [G01](./guides/G01_modbus_rs485_lvgl.md)。

## 分层

| 层 | 路径 | 说明 |
|----|------|------|
| 开放业务 | `main/`、`ui/themes/`、`spiffs_image/` | 可改源码 |
| 开放外设 API | `main/app/app_*.h` | RS485、Modbus、蜂鸣、共存、自检 |
| 总线桥接 / 点表 | `app_bus_bridge*` · `app_modbus_map*` | 默认已编入；点表改 `app_modbus_map_config.h` |
| 本板组件 | `board_bsp` · `board_als` · `board_zigbee` · `board_rtc` | 显示 / ALS / UART mux / RTC |
| 云 / BT | `cloud_wifi` · `bt_ctrl` · `hub_core` | Wi‑Fi、MQTT、Hub 模型 |

```c
#include "app_api.h"
#include "board_api.h"
```

## 文档地图

| 类型 | 入口 |
|------|------|
| 仓库总入口 | [docs/README.md](../../README.md) |
| 怎么二次开发 | [00](./00_secondary_dev.md) |
| 产品方向 | [G00](./guides/G00_directions.md) |
| 本板 ALS / Zigbee | [21](./21_als_zigbee_rtc.md) |
| 函数表 | [DEV_API.md](../../DEV_API.md) |
| 技术分章 | 本目录 02–20 |

---

[← 目录](./README.md) | [环境与编译 →](./02_build.md)
