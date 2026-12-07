# SM-43P-ESP32-S3-02 · Hub UI SDK

**Organization:** [portworld-solu](https://github.com/portworld-solu)  
**Public repo:** https://github.com/portworld-solu/SM-43P-ESP32-S3-02  
**Board:** **YC-S3-02** (SM43P 系列第二代面板) · ESP32-S3-WROOM-1-N16R8 · 480×480 RGB  

Open-source ESP-IDF Hub firmware for the **S3-02** board: RGB/GT911 bring-up, Wi‑Fi + Bemfa MQTT, BLE/Mesh, RS485/Modbus, **CH390 Ethernet with CS/INT swapped**, **UART0 RS485↔Zigbee mux (ZYZBP008)**, and **ALS / IR proximity**. All board/cloud/hub sources are **editable C** (no sealed `.a`).

| Related public repo | Board | Role |
|---------------------|-------|------|
| **This repo** | **YC-S3-02** | Hub SDK + Zigbee/ALS/CH390 swap |
| [YC-SM43P-ESP32-S3](https://github.com/portworld-solu/YC-SM43P-ESP32-S3) | **YC-SM43P** (第一代) | 通用 Hub SDK（无 Zigbee / 光感，CH390 脚位不同） |

不要把本仓的 `sdkconfig.board.yc_s3_02.defaults` 合回第一代仓库。

中文文档：[docs/README.md](docs/README.md) · 适配差异：[docs/BOARD_YC_S3_02_ADAPT.md](docs/BOARD_YC_S3_02_ADAPT.md) · 引脚与原理图：[docs/BOARD_PINOUT.md](docs/BOARD_PINOUT.md) · **分支说明：** [docs/BRANCHES.md](docs/BRANCHES.md) · git 操作：[docs/GIT_WORKFLOWS.md](docs/GIT_WORKFLOWS.md) · 发布记录：[docs/GITHUB_PUBLISH.md](docs/GITHUB_PUBLISH.md)

---

## Branches in this repo

同一仓库、同一块 YC-S3-02 板，用分支区分固件。默认网页是 **`main`**。

| Branch | Product | Local tree (lab) | Clone |
|--------|---------|------------------|--------|
| **`main`** | Hub UI SDK（本文） | `customer_sdk_yc_s3_02` | `git clone -b main --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git` |
| **`product/zb-gw`** | Zigbee 网关（屏 + ZYZBP008） | `customer_sdk_yc_s3_02_zb_gw` | `git clone -b product/zb-gw --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git` |
| **`product/efc`** | LVGL9 EFC / GIF 演示 | `customer_sdk_yc_s3_02_efc` | `git clone -b product/efc --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git` |

不要把 `product/*` merge 回 `main`（网关会占死 UART0；EFC 是 LVGL 9）。详细操作：[docs/GIT_WORKFLOWS.md](docs/GIT_WORKFLOWS.md)。

---

## Why a separate GitHub repo?

第一代公开仓是 `YC-SM43P-ESP32-S3`。本板相对第一代有电路差异，若混在同一仓库里，客户很容易烧错引脚。因此独立命名为 **`SM-43P-ESP32-S3-02`**。

| 项目 | YC-SM43P（第一代仓） | **本仓 YC-S3-02** |
|------|----------------------|-------------------|
| CH390 CS | NCA9555 P0.5 | MCU **GPIO6** |
| CH390 INT | MCU GPIO6 | NCA9555 **P0.5**（轮询） |
| UART0 | 仅 RS485 | GT4157：**RS485 ↔ Zigbee (ZYZBP008)** |
| 光感 / 红外 | 无 | J6 Light FPC + `Light_INT` (P1.6) |
| 背光 | 板级默认不同 | MCU **GPIO4** LEDC PWM |

---

## Highlights

| Item | Detail |
|------|--------|
| MCU | ESP32-S3-WROOM-1-N16R8 (16 MB Flash · 8 MB PSRAM) |
| Display | ST7701S RGB565 · **480×480** · GT911 touch (I2C GPIO7/15) |
| IO expander | **NCA9555** @ 0x20（LCD SPI / RST / TP_RST / ETH / Zigbee / ALS INT） |
| Ethernet | CH390D SPI（CS=GPIO6，INT=P0.5） |
| Zigbee | ZYZBP008-GW07，UART0 经模拟开关与 RS485 互斥 |
| ALS / IR | 与触摸同 I2C；INT → NCA9555 P1.6 |
| UI | Ten Hub themes (`slate` default) + SPIFFS icons |
| Connectivity | Wi‑Fi STA, Bemfa MQTT, BLE / Mesh |
| Field bus | RS485 / Modbus APIs (`main/app`) |

---

## Hardware (this board)

MCU RGB / UART / CH390 SPI:

![ESP32-S3 MCU](docs/images/mcu_esp32s3_s3_02.png)

NCA9555 expander (Zigbee / ALS / Ethernet bits):

![NCA9555](docs/images/nca9555_expander_s3_02.png)

Light / proximity sensor FPC (shares TP I2C):

![Light sensor](docs/images/light_sensor_fpc.png)

ZYZBP008 Zigbee module:

![ZYZBP008](docs/images/zigbee_zyzbp008.png)

Pin tables: [docs/BOARD_PINOUT.md](docs/BOARD_PINOUT.md).

---

## What you get

| Path | Role |
|------|------|
| `components/board_bsp` | RGB LCD, GT911, NCA9555, CH390, backlight, beep |
| `components/board_als` | Ambient light + IR proximity |
| `components/board_zigbee` | UART0 mux + ZYZBP008 probe |
| `components/hub_core` | Hub device / room model (`hub_model`) |
| `components/cloud_wifi` | Wi‑Fi STA + Bemfa MQTT |
| `components/bt_ctrl` | BLE / Mesh control |
| `main/hub_ui` | Hub UI chrome |
| `main/app` | RS485 / Modbus / GPIO helpers |
| `ui/themes/*` | Ten Hub visual themes |
| `spiffs_image` | Icons / assets |
| `config/sdkconfig.board.yc_s3_02.defaults` | **This board** pin overlay |

---

## Quick start

**Requirements:** ESP-IDF **5.5.x**, target **esp32s3**.

```powershell
git clone https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
cd SM-43P-ESP32-S3-02
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

Include the **storage / SPIFFS** partition or icons stay blank. Theme: `main/app_ui_theme_select.h` (e.g. `APP_UI_THEME_SLATE`).

---

## Secondary-dev APIs (new peripherals)

```c
#include "board_als.h"
#include "board_uart_mux.h"
#include "board_zigbee.h"

board_als_sample_t s;
(void)board_als_read(&s);              /* lux / ps / ir_dist_cm */

board_zigbee_probe_result_t zb;
(void)board_zigbee_probe(&zb, false);  /* probe then restore RS485 */

(void)board_uart0_claim_zigbee();      /* product holds UART0 for Zigbee */
(void)board_uart0_claim_rs485();
```

**Rules:** UART0 RS485 and Zigbee are **mutually exclusive** (`app_rs485_set_suspended` on mux change). Do not block RS485 / Modbus / ALS I2C inside LVGL callbacks.

**客户切换手册（含 GT4157 原理图与逐步操作）：** [docs/HOWTO_SWITCH_RS485_ZIGBEE.md](docs/HOWTO_SWITCH_RS485_ZIGBEE.md)

UART0 模拟开关（COM = MCU UART；NO = RS485；NC = Zigbee）：

![GT4157 UART mux](docs/images/uart0_gt4157_mux.png)

| 要做的事 | 调用 |
|----------|------|
| 默认 / 回到 485 | `board_uart0_claim_rs485()`（开机已调用） |
| 占用 UART0 给 Zigbee | `board_uart0_claim_zigbee()` |
| 只探测模组，测完回 485 | `board_zigbee_probe(&zb, false)` |

Full API: [docs/DEV_API.md](docs/DEV_API.md).

---

## Links

- Org: https://github.com/portworld-solu  
- This repo: https://github.com/portworld-solu/SM-43P-ESP32-S3-02  
- First-gen SM43P SDK: https://github.com/portworld-solu/YC-SM43P-ESP32-S3  
