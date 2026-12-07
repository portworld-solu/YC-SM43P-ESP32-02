# 7. 以太网

CH390 SPI 以太网在 `components/board_bsp`（源码可改）。与 RS485 共用板级 SPI 时，突发写总线前会经 `app_coexist` 暂停 ETH 流量。

```c
#include "board_ethernet_ch390.h"
#include "app_coexist.h"
```

| API | 作用 |
|-----|------|
| `board_ethernet_ch390_init` / `try_start` | 初始化 / 启动 |
| `get_ip` / `link_up` / `get_link_info` | 链路与 IP |
| `set_traffic_paused` | 暂停 SPI（RS485 突发时由 `app_coexist_*_rs485_burst` 调用） |

重负载前：`app_coexist_before_ethernet_work()`。

引脚与使能：`docs/BOARD_PINOUT.md` · menuconfig Board / CH390 · 场景见 [G04](./guides/G04_eth_rs485_gateway.md)。

---

[← 蓝牙 BLE / Mesh](./06_bt.md) | [目录](./README.md) | [背光 →](./08_backlight.md)

> 权威定义以头文件与源码为准（`components/*/include`、`main/app/*.h`）。本工程组件均为可编辑源码。
