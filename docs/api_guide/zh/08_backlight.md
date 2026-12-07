# 8. 背光

```c
#include "withthewind_board_lvgl_init.h"
#include "hub_device_ui.h"
```

`board_backlight_init` → 首帧后 `board_backlight_on/set(0..100)`。设置页：`hub_device_brightness_get/apply_effective`。

---

[← 以太网](./07_eth.md) | [目录](./README.md) | [蜂鸣器 →](./09_beep.md)

> 权威定义以头文件与源码为准（`components/*/include`、`main/app/*.h`）。本工程组件均为可编辑源码。
