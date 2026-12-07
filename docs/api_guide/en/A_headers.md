# Appendix A: Header index

## Open layer (prefer for secondary development)

| Feature | Header |
|---------|--------|
| Umbrella include | `main/app/app_api.h` |
| Board umbrella | `main/app/board_api.h` |
| Board self-test | `main/app/app_board_test.h` |
| Beep pulse | `main/app/app_beep.h` |
| Coexistence | `main/app/app_coexist.h` |
| GPIO_OUT / DE | `main/app/app_gpio_out.h` |
| RS485 | `main/app/app_rs485.h` |
| Modbus | `main/app/app_modbus_rtu.h` |
| Map API | `main/app/app_modbus_map.h` |
| Map config (edit this) | `main/app/app_modbus_map_config.h` |
| UI ↔ bus bridge | `main/app/app_bus_bridge.h` |
| Wi-Fi helpers | `main/app/app_wifi_util.h` |
| Low power | `main/app/app_low_power.h` |
| GUI post | `main/gui/gui_task.h` |
| Expander | `components/board_bsp/include/board_io_expander.h` |

## Component public headers (editable sources)

| Feature | Header |
|---------|--------|
| Wi-Fi | `wifi_management.h` |
| MQTT | `wifi_bemfa_client.h` |
| Bluetooth | `bt_management.h` / `bt_proto.h` |
| Ethernet (high-level) | `board_eth.h` |
| Ethernet (driver) | `board_ethernet_ch390.h` |
| ALS / IR | `board_als.h` |
| Zigbee / UART mux | `board_uart_mux.h` · `board_zigbee.h` |
| RTC | `board_rtc.h` |
| Backlight / beep HW | `withthewind_board_lvgl_init.h` |
| Hub model | `hub_model.h` |
| Hub UI | `hub_ui.h` |

Full table: [DEV_API.md](../../DEV_API.md)

Minimal reference (optional, no map): `main/app/examples/app_bus_bridge_example.h`

---

[← FAQ](./20_faq.md) | [README](./README.md)

> Authoritative definitions: component headers and `main/app/*.h`. All SDK components are editable source.
