# 文档（YC-S3-02 Hub SDK）

本仓 GitHub 分支 **`main`**。其它固件见 [BRANCHES.md](./BRANCHES.md)。

客户文档只有两条线，不要交叉着翻：

| 你要做的事 | 打开 | 不要当操作手册用 |
|------------|------|------------------|
| 开箱、烧录、接线、换皮、现场切 UART0 | **[sop/](./sop/README.md)** | `guide/` 分章 |
| 改代码：点表、线程、产品方向、本板 API | **[guide/](./guide/README.md)** | `sop/` 逐步截图 |

硬件事实（引脚 / 原理图 / 函数表）放在本目录，两线共用。

## 现场 SOP

中英成对，按序号跟做：[sop/README.md](./sop/README.md)

## 二次开发

从 [guide/zh/00_secondary_dev.md](./guide/zh/00_secondary_dev.md) 开始（[EN](./guide/en/00_secondary_dev.md)）。目录：[guide/README.md](./guide/README.md)。

## 本板事实

| 文档 | 用途 |
|------|------|
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 引脚与原理图 |
| [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md) | UART0：RS485 ↔ Zigbee（含 GT4157 图） |
| [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md) | 相对第一代的电路差异 |
| [DEV_API.md](./DEV_API.md) | 板级 / 开放层函数表 |
| [BRANCHES.md](./BRANCHES.md) | `main` / `product/zb-gw` / `product/efc` |

原理图 PNG：[`images/`](./images/)。

## 同一件事只留一份正文

| 主题 | 跟做（sop） | 原理 / API（guide） |
|------|-------------|---------------------|
| 烧录 | sop 01–02 | — |
| 换皮 / 主题 | sop 05-2、06 | G07、THEME（可选长文） |
| 屏控 RS485 | **sop 07**（改点表、接线） | **G01**（队列、禁止 LVGL 阻塞） |
| UART0 切换 | sop 08 短步骤 | **HOWTO**（电路 + API，正文只这一份） |
