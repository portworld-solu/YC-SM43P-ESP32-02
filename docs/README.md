# 文档（YC-S3-02 Hub SDK）

本仓 GitHub 分支 **`main`**。其它固件见 [BRANCHES.md](./BRANCHES.md)。

客户二次开发从 **[guide/](./guide/README.md)** 进入。烧录命令见仓库根 [README](../README.md) 的 Quick start。

## 二次开发

从 [guide/zh/00_secondary_dev.md](./guide/zh/00_secondary_dev.md) 开始（[EN](./guide/en/00_secondary_dev.md)）。

| 目标 | 打开 |
|------|------|
| 怎么改代码 | [00](./guide/zh/00_secondary_dev.md) |
| 屏控 Modbus | [G01](./guide/zh/G01_modbus_rs485_lvgl.md) |
| UART0 RS485 ↔ Zigbee | [HOWTO](./HOWTO_SWITCH_RS485_ZIGBEE.md) |
| 本板 ALS / Zigbee / RTC | [21](./guide/zh/21_als_zigbee_rtc.md) |
| 产品方向 | [G00](./guide/zh/G00_directions.md) |
| 函数表 | [DEV_API.md](./DEV_API.md) |

## 本板事实

| 文档 | 用途 |
|------|------|
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 引脚与原理图 |
| [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md) | UART0 切换（含 GT4157 图） |
| [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md) | 相对第一代的电路差异 |
| [DEV_API.md](./DEV_API.md) | 板级 / 开放层函数表 |
| [BRANCHES.md](./BRANCHES.md) | `main` / `product/zb-gw` / `product/efc` |

原理图 PNG：[`images/`](./images/)。
