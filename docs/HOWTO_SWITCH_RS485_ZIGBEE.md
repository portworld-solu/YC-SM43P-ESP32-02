# 客户手册：Zigbee 与 RS485 功能切换

本板 **UART0 只有一条**，经两颗 **GT4157** 模拟开关接到 RS485 **或** Zigbee 模组（ZYZBP008），**不能同时使用**。出厂固件默认走 **RS485**。

仓库：[portworld-solu/SM-43P-ESP32-S3-02](https://github.com/portworld-solu/SM-43P-ESP32-S3-02)

---

## 1. 先看电路（怎么切过去）

MCU 的 `UART_RXD0` / `UART_TXD0`（GPIO44 / GPIO43）接到开关的 **COM**。  
NCA9555 的 **GPIO_SW（P1.2）** 经三极管 Q2 **反相** 后驱动开关脚 **S（SW_S）**：

![UART0 GT4157 mux](images/uart0_gt4157_mux.png)

原理图约定：`S = 1` 时 COM 接 **NO**；`S = 0` 时 COM 接 **NC**。

| 你要的功能 | GPIO_SW (P1.2) | Q2 | SW_S | COM 接到 | 模组电源 `RF_PWREN_H` |
|------------|----------------|----|------|----------|------------------------|
| **RS485**（默认） | 低 | 截止 | 高 | **NO**（`UART_*_NO` → 485 收发器） | 关 |
| **Zigbee** | 高 | 导通 | 低 | **NC**（`UART_*_NC` → ZYZBP008 TX/RX） | 开，并脉冲 `ZY_RST` |

不要用手拨开关：板上没有拨码，全部由固件改 `GPIO_SW`。

---

## 2. 出厂默认

启动时 `main.c` 调用：

```c
board_uart0_claim_rs485();
```

效果：模拟开关切到 NO、Zigbee 射频断电。此时按 [user_notes 第 7 篇](user_notes/SM43P-ESP32/zh/07_用屏控RS485设备.md) 接 A/B 即可控 485 设备。

串口日志类似：

```text
UART0 mux → RS485
UART0 route → RS485
```

---

## 3. 操作方法（二次开发）

统一头文件：

```c
#include "board_uart_mux.h"
#include "board_zigbee.h"
```

`menuconfig` / `config/sdkconfig.board.yc_s3_02.defaults` 中保持 `CONFIG_APP_ENABLE_ZIGBEE=y`（本仓默认已开）。

### 3.1 切到 Zigbee（占用 UART0）

```c
esp_err_t err = board_uart0_claim_zigbee();
if (err != ESP_OK) {
    /* 扩展器未初始化或 Zigbee 编译关掉 */
}
```

固件会依次：

1. `GPIO_SW = 1` → 开关切到 NC（Zigbee）
2. 打开 `RF_PWREN_H`
3. 脉冲 `ZY_RST`
4. 通知回调：RS485 任务 **挂起**（`app_rs485_set_suspended(true)`），避免抢同一串口

成功判据：日志出现 `UART0 mux → Zigbee` / `UART0 route → Zigbee`；此后 UART0 只给 Zigbee Host 用。

### 3.2 切回 RS485

```c
esp_err_t err = board_uart0_claim_rs485();
```

固件会关 Zigbee 电源，再把开关打回 NO，并恢复 RS485 任务。

成功判据：日志 `UART0 mux → RS485`；485 从站重新能被屏控。

### 3.3 只探测一下模组（测完自动回 485）

适合产测 / 确认模组在位，**不**长期占 UART0：

```c
board_zigbee_probe_result_t zb;
(void)board_zigbee_probe(&zb, false);   /* false = 测完恢复 RS485 */

/* zb.at_ok / zb.banner / zb.hint */
```

第二个参数为 `true` 时：测完 **保持** Zigbee 路由（等同于探测 + `claim_zigbee`）。

### 3.4 整机默认改成 Zigbee 产品

打开 `main/main.c`，把启动时的：

```c
board_uart0_claim_rs485();
```

改成：

```c
board_uart0_claim_zigbee();
```

重新编译烧录。此后开机不再走 485。若产品是「屏中控 + Zigbee 网关」，请 clone 本仓分支 `product/zb-gw`（`main` 不含完整网关 UI，且不要把该分支 merge 回来）。

### 3.5 查询当前路由

```c
if (board_uart0_is_zigbee()) {
    /* 当前是 Zigbee */
} else {
    /* 当前是 RS485 */
}
```

---

## 4. 接线对照

| 功能 | 板端 | 注意 |
|------|------|------|
| RS485 | 485 A/B（走 `UART_*_NO`） | 切换到 Zigbee 后总线无主机，从站不会被屏控 |
| Zigbee | 板载 ZYZBP008，经 `UART_*_NC` | 切换时模组会复位，入网状态以模组固件为准 |
| UART0 引脚 | MCU GPIO43 TX / GPIO44 RX | 不要再把 USB 串口监视占用同一 UART0 |

现场操作顺序建议：

1. 需要控 485 灯/继电器 → 保持默认或执行 `claim_rs485` → 接 A/B。  
2. 需要 Zigbee 入网/AT → 先停 485 业务 → `claim_zigbee` → 再发 Host 协议。  
3. 用完 Zigbee → `claim_rs485`，再操作 485。

---

## 5. 特殊情况

| 现象 | 原因 | 处理 |
|------|------|------|
| 切了 Zigbee，485 灯不再动 | 互斥，RS485 已 suspend | 调用 `board_uart0_claim_rs485()` |
| `claim_zigbee` 返回 `NOT_SUPPORTED` | `CONFIG_APP_ENABLE_ZIGBEE` 未开，或扩展器未 init | 打开 Kconfig 后 `fullclean` 再编；确认显示/NCA9555 已启动 |
| AT 探测失败 | 模组未上电、复位时序、波特率 | 看 `board_zigbee_probe` 的 `zb.hint`；确认 `RF_PWREN_H`、`ZY_RST` |
| 日志有 mux 切换但模组无响应 | 焊盘/排针、SW_S 电平 | 对照本节原理图测 `SW_S`：Zigbee 时应为低，RS485 时应为高 |
| 与 USB 监视抢串口 | 控制台也用了 UART0 | 把 console 改到 USB Serial/JTAG 或其它 UART |

**红线：** 不要在 LVGL 回调里调用 `claim_*` / `board_zigbee_probe`（会延时上电与复位）。放到业务任务或 `gui_task` 之外。

---

## 6. 源码位置

| 文件 | 作用 |
|------|------|
| `components/board_zigbee/include/board_uart_mux.h` | `claim_zigbee` / `claim_rs485` |
| `components/board_zigbee/board_zigbee.c` | 切换 + 探测 |
| `components/board_bsp/src/board_io_expander.c` | `GPIO_SW` 电平 |
| `main/main.c` | 开机默认 `claim_rs485` |

现场 SOP：[user_notes/SM43P-ESP32/zh/08_Zigbee与RS485切换.md](user_notes/SM43P-ESP32/zh/08_Zigbee与RS485切换.md)
