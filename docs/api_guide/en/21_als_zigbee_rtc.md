# 21. ALS / Zigbee / RTC (YC-S3-02)

This board adds ALS/IR, a UART0 analog mux, and RTC versus first-gen SM43P. Pins: [BOARD_PINOUT.md](../../BOARD_PINOUT.md). API table: [DEV_API.md](../../DEV_API.md) §4.

---

## ALS / IR proximity

Shares **TP I2C** (GPIO15/7) with GT911 / AHT20 / RTC. INT → NCA9555 **P1.6**.

```c
#include "board_als.h"

board_als_init();
board_als_sample_t s;
if (board_als_read(&s) == ESP_OK) {
    /* s.lux, s.ps, s.ir_dist_cm, s.int_high */
}
(void)board_als_ir_blink(3); /* NOT_SUPPORTED on some chips */
```

Do not `scan_bus` / `probe` inside LVGL callbacks. Pause AHT20 / RTC I2C while ALS owns the bus.

---

## UART0: RS485 ↔ Zigbee

Customer SOP (GT4157 schematic): **[HOWTO_SWITCH_RS485_ZIGBEE.md](../../HOWTO_SWITCH_RS485_ZIGBEE.md)**.

```c
#include "board_uart_mux.h"
#include "board_zigbee.h"

board_zigbee_probe_result_t zb;
(void)board_zigbee_probe(&zb, false); /* restore RS485 after probe */

(void)board_uart0_claim_zigbee();
(void)board_uart0_claim_rs485();      /* boot default */
```

Mutually exclusive with RS485; claiming Zigbee sets `app_rs485_set_suspended(true)`.  
**Full Zigbee gateway firmware** is branch `product/zb-gw` — do not merge into `main`. See [BRANCHES.md](../../BRANCHES.md).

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

`board_rtc_get_snapshot` is UI-safe; set time from a background task.

---

## Board self-test

`app_board_test.h` and [DEV_API.md](../../DEV_API.md) §6.

---

[← RF coexistence](./12_coexist.md) | [README](./README.md)
