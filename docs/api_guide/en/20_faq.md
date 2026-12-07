# 20. FAQ

| Issue | Action |
|-------|--------|
| Blank icons | Flash `storage`; PNG + POSIX FS; see [16_icons](./16_icons.md) |
| RS485 no reply | DE polarity, A/B, termination; console on UART0?; `app_rs485_is_ready` |
| Modbus read fails after init | Slave / baud / FC; prove `read_holding` without UI first |
| Touch toggles but no bus write | Check `app_modbus_map_config.h` for that `(room,slot)` + `enabled`; callback must call `notify_widget` |
| Touch stutter | Never `app_modbus_*` / long `read` in LVGL callbacks; use the bridge queue |
| Missing expander symbols at link | Include `board_io_expander.h` and rebuild `board_bsp` |
| No beep on tap | `app_beep_click_if_enabled`; settings click_sound |
| AHT20 missing / offset | Log `AHT20 ready`; edit `main/board/aht20_calib.h`; settings fine-tune |
| AI says “copy bus_bridge example” | Product already has `app_bus_bridge.c`; edit the map; do not link the example alongside it |
| ETH drops during RS485 | Use `app_rs485_write` (includes coexist pause) |

More: [THEME §12.6](../../THEME_SECONDARY_DEV_EN.md) · [G01](./guides/G01_modbus_rs485_lvgl.md)

---

[← Control map](./19_control_map.md) | [README](./README.md) | [Headers →](./A_headers.md)

> Authoritative definitions: component headers and `main/app/*.h`. All SDK components are editable source.
