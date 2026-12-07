# 21. ALS / Zigbee / RTC（YC-S3-02）

## ALS / 红外接近

```c
#include "board_als.h"

board_als_init();
board_als_sample_t s;
if (board_als_read(&s) == ESP_OK) {
    /* s.lux, s.ps, s.ir_dist_cm, s.int_high */
}
(void)board_als_ir_blink(3); /* 芯片不支持则 NOT_SUPPORTED */
```

- 总线：TP I2C（与 GT911/AHT20/RTC 共享）  
- INT：NCA9555 P1.6  
- 勿在 LVGL 回调里 `scan_bus` / `probe`

## Zigbee / UART0

```c
#include "board_uart_mux.h"
#include "board_zigbee.h"

board_zigbee_probe_result_t zb;
(void)board_zigbee_probe(&zb, false); /* 测完恢复 RS485 */

(void)board_uart0_claim_zigbee();
/* … 使用 UART0 … */
(void)board_uart0_claim_rs485();
```

与 RS485 **互斥**；切 Zigbee 时 `app_rs485_set_suspended(true)`。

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

## 板级自检

见 `app_board_test.h` 与 [DEV_API.md](../../DEV_API.md) §6。

---

[← 头文件索引](./A_headers.md) | [目录](./README.md)
