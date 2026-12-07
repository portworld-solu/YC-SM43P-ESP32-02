# Documentation（YC-S3-02 Hub SDK）

本仓 GitHub 分支 **`main`**。其它固件见 [BRANCHES.md](./BRANCHES.md)。

## 按角色选入口

| 你是谁 | 先打开 |
|--------|--------|
| 开箱 / 烧录 / 现场 | [user_notes/SM43P-ESP32/](./user_notes/SM43P-ESP32/README.md) |
| 二次开发（改主题、Modbus、网络） | [api_guide/zh/README.md](./api_guide/zh/README.md) · [EN](./api_guide/en/README.md) |
| 看引脚 / 原理图 | [BOARD_PINOUT.md](./BOARD_PINOUT.md) |
| UART0 在 RS485 与 Zigbee 之间切换 | [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md) |
| 和第一代 SM43P 有何不同 | [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md) |
| 查函数表 | [DEV_API.md](./DEV_API.md) |

## 文档地图

| 文档 | 用途 |
|------|------|
| [BRANCHES.md](./BRANCHES.md) | `main` / `product/zb-gw` / `product/efc` |
| [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md) | GT4157 切换 SOP |
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 引脚与原理图 |
| [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md) | 相对第一代的电路差异 |
| [ARCHITECTURE_EN.md](./ARCHITECTURE_EN.md) | 软件分层 |
| [LAYERED_SDK.md](./LAYERED_SDK.md) | 组件归属 |
| [DEV_API.md](./DEV_API.md) | 板级 / 开放层 API 表 |
| [THEME_SECONDARY_DEV.md](./THEME_SECONDARY_DEV.md) / [EN](./THEME_SECONDARY_DEV_EN.md) | 二次开发总览（主题、点表、FAQ） |
| [CUSTOMER_API_GUIDE.md](./CUSTOMER_API_GUIDE.md) | 分章手册最短入口 |
| [api_guide/](./api_guide/README.md) | 分章 API + 场景指南 G00–G07 |
| [user_notes/SM43P-ESP32/](./user_notes/SM43P-ESP32/README.md) | 现场 SOP（中英成对） |

原理图 PNG：[`images/`](./images/)。

## 三条线不要混着写

| 材料 | 写法 | 不要写进去 |
|------|------|------------|
| **user_notes** | 准备 → 操作 → 排障 | 架构长文、API 清单 |
| **THEME_*** | 改哪里、怎么编 | 逐步截图 |
| **api_guide** | 哪个函数、哪条线程、哪种产品形态 | 开箱步骤 |

二次开发建议顺序：烧录确认（user_notes 01–02）→ [00 怎么开始](./api_guide/zh/00_secondary_dev.md) → 按目标选 G00/G01 或 [HOWTO UART0](./HOWTO_SWITCH_RS485_ZIGBEE.md)。
