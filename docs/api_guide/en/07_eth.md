# 7. Ethernet

CH390 SPI Ethernet lives in `components/board_bsp` (editable source). When RS485 shares the board SPI path, ETH traffic is paused via `app_coexist` during bus bursts.

```c
#include "board_ethernet_ch390.h"
#include "app_coexist.h"
```

| API | Role |
|-----|------|
| `board_ethernet_ch390_init` / `try_start` | Init / start |
| `get_ip` / `link_up` / `get_link_info` | Link and IP |
| `set_traffic_paused` | Pause SPI (used by `app_coexist_*_rs485_burst` during RS485 bursts) |

Before heavy ETH work: `app_coexist_before_ethernet_work()`.

Pins / enable: `docs/BOARD_PINOUT.md` · menuconfig Board / CH390 · scenario: [G04](./guides/G04_eth_rs485_gateway.md).

---

[← Bluetooth](./06_bt.md) | [README](./README.md) | [Backlight →](./08_backlight.md)

> Authoritative definitions: component headers and `main/app/*.h`. All SDK components are editable source.
