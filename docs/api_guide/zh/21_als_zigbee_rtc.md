# 21. ALS / Zigbee / RTC（YC-S3-02）

本板相对第一代多了光感/红外、UART0 模拟开关、RTC。引脚表：[BOARD_PINOUT.md](../../BOARD_PINOUT.md)。函数表：[DEV_API.md](../../DEV_API.md) §4。

---

## ALS / 红外接近

与 GT911 / AHT20 / RTC **共用 TP I2C**（GPIO15/7）。INT → NCA9555 **P1.6**。

```c
#include "board_als.h"

board_als_init();
board_als_sample_t s;
if (board_als_read(&s) == ESP_OK) {
    /* s.lux, s.ps, s.ir_dist_cm, s.int_high */
}
(void)board_als_ir_blink(3); /* 芯片不支持则 NOT_SUPPORTED */
```

不要在 LVGL 回调里 `scan_bus` / `probe`。占用总线时对 AHT20 / RTC 调用 `*_pause_i2c`。

---

## UART0：RS485 ↔ Zigbee

客户操作步骤（含 GT4157 图）：**[HOWTO_SWITCH_RS485_ZIGBEE.md](../../HOWTO_SWITCH_RS485_ZIGBEE.md)**。

```c
#include "board_uart_mux.h"
#include "board_zigbee.h"

board_zigbee_probe_result_t zb;
(void)board_zigbee_probe(&zb, false); /* 测完恢复 RS485 */

(void)board_uart0_claim_zigbee();     /* 产品长期占口 */
(void)board_uart0_claim_rs485();      /* 开机默认；切回 485 */
```

与 RS485 **互斥**；切 Zigbee 时 `app_rs485_set_suspended(true)`。  
**Zigbee 网关整机**（屏 + Host）在分支 `product/zb-gw`，不要合回 `main`。见 [BRANCHES.md](../../BRANCHES.md)。

---

## RTC

```c
#include "board_rtc.h"

board_rtc_init();
board_rtc_snapshot_t snap;
if (board_rtc_get_snapshot(&snap)) {
    char buf[16];
    board_rtc_format_clock(&snap, buf, sizeof(buf));
}
```

`board_rtc_get_snapshot` 可在 UI 上下文读；写时间放到后台任务。

---

## 板级自检

`app_board_test.h` 与 [DEV_API.md](../../DEV_API.md) §6。

---

[← 射频共存](./12_coexist.md) | [目录](./README.md)
