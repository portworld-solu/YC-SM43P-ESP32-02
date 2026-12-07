# YC-S3-02 适配说明

本文件属于 **YC-S3-02** Hub SDK（GitHub 分支 `main`）。不要把本板 `sdkconfig.board.yc_s3_02.defaults` 合回第一代仓 [YC-SM43P-ESP32-S3](https://github.com/portworld-solu/YC-SM43P-ESP32-S3-01)。

## 相对旧 SM43P 的硬件变更

| 类别 | 旧板 | 新板（YC-S3-02） |
|------|------|------------------|
| CH390 CS | NCA9555 P0.5 | MCU **GPIO6** |
| CH390 INT | MCU GPIO6 | NCA9555 **P0.5**（轮询） |
| 背光 | （曾用扩展器 PWM） | MCU **GPIO4** LEDC |
| 蜂鸣 | P1.1 | 不变 |
| UART0 | 仅 RS485 | GT4157：**RS485 ↔ Zigbee** |
| 光感 / 红外接近 | 无 | Light FPC + `Light_INT`(P1.6) |

## SDK 落点

| 能力 | 组件 / API |
|------|------------|
| 扩展器引脚 / mux / Zigbee 电源 | `components/board_bsp` → `board_io_expander.h` |
| CH390 | `board_ethernet_ch390.*`（软 CS + INT 轮询） |
| ALS + IR | `components/board_als` → `board_als.h` |
| UART mux / Zigbee 探测 | `components/board_zigbee` → `board_uart_mux.h` / `board_zigbee.h` |
| 引脚预设 | `config/sdkconfig.board.395hsd.defaults` |

## 启动顺序（`main.c`）

1. 显示 / 触摸 / NCA9555  
2. CH390 init + try_start  
3. `board_uart0_claim_rs485()`（默认 485，关 RF）  
4. `board_als_init()`（后台 probe，软失败）  
5. RS485 init + 注册 UART0 路由回调（切 Zigbee 时 `app_rs485_set_suspended(true)`）

## 二次开发速查

```c
#include "board_als.h"
#include "board_uart_mux.h"
#include "board_zigbee.h"

/* 读环境光 / 接近 */
board_als_sample_t s;
if (board_als_read(&s) == ESP_OK) { /* s.lux, s.ps, s.ir_dist_cm */ }

/* 切到 Zigbee 并 AT 探测；测完恢复 485 */
board_zigbee_probe_result_t zb;
(void)board_zigbee_probe(&zb, false);

/* 产品侧长期占用 Zigbee */
(void)board_uart0_claim_zigbee();
/* … 用 UART0 … */
(void)board_uart0_claim_rs485();
```

## Kconfig 推荐值

| 选项 | 值 |
|------|----|
| `BOARD_ETH_CH390_CS_VIA_IO_EXPANDER` | n |
| `BOARD_ETH_CH390_SPI_CS_PIN` | 6 |
| `BOARD_ETH_CH390_INT_VIA_IO_EXPANDER` | y |
| `BOARD_ETH_CH390_SPI_CLOCK_MHZ` | 4 |
| `APP_ENABLE_ALS` / `APP_ENABLE_ZIGBEE` | y |

改引脚后请 `idf.py fullclean` 再编译。函数表：[DEV_API.md](./DEV_API.md)。UART0 切换：[HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md)。
