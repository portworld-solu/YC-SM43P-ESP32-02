# 20. FAQ

| 问题 | 处理 |
|------|------|
| 图标空白 | flash `storage`；确认 PNG + POSIX FS；见 [16_icons](./16_icons.md) |
| RS485 无响应 | DE 极性、A/B、终端电阻；控制台是否占 UART0；`app_rs485_is_ready` |
| Modbus 读失败但 init 成功 | 从站地址、波特率、功能码；无 UI 先 `read_holding` 验证 |
| 点了开关总线无写 | 查 `app_modbus_map_config.h` 是否有该 `(room,slot)` 且 `enabled`；回调是否调了 `notify_widget` |
| 触摸卡顿 | 禁止在 LVGL 回调里 `app_modbus_*` / 长 `read`；走桥接队列 |
| 链接找不到 expander 符号 | 包含 `board_io_expander.h` 且 `board_bsp` 已编入 |
| 按键无蜂鸣 | `app_beep_click_if_enabled`；设置页 click_sound |
| AHT20 无数据 / 偏差大 | 日志 `AHT20 ready`；改 `main/board/aht20_calib.h`；设置页可微调 |
| AI 建议复制 bus_bridge example | 产品已集成 `app_bus_bridge.c`；优先改点表，勿与 example 同名符号同时编译 |
| ETH 与 RS485 互扰 | 总线写走 `app_rs485_write`（含 coexist pause） |

更完整排障：[THEME §12.6](../../THEME_SECONDARY_DEV.md) · [G01](./guides/G01_modbus_rs485_lvgl.md)

---

[← 控制通路](./19_control_map.md) | [目录](./README.md) | [头文件索引 →](./A_headers.md)

> 权威定义以头文件与源码为准（`components/*/include`、`main/app/*.h`）。本工程组件均为可编辑源码。
