# Secondary-development guide (English)

中文：[../zh/README.md](../zh/README.md) · Doc index: [../../README.md](../../README.md)

Field SOP: [../../sop/README.md](../../sop/README.md)

## Start here

1. [**0. Getting started**](./00_secondary_dev.md)
2. [**G00. Product directions**](./G00_directions.md)
3. [**G01. Modbus + RS485 + LVGL**](./G01_modbus_rs485_lvgl.md) — code; field steps: [sop 07](../../sop/en/07_Control_devices_over_RS485.md)
4. [**21. ALS / Zigbee / RTC**](./21_als_zigbee_rtc.md) · [UART0 HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)
5. API table: [DEV_API.md](../../DEV_API.md)

UART0 defaults to **RS485** and is exclusive with Zigbee. Gateway firmware is branch `product/zb-gw` — do not merge it into `main`.

## Scenario guides

| Guide | Focus |
|-------|--------|
| [G00](./G00_directions.md) | Pick a product shape |
| [G01](./G01_modbus_rs485_lvgl.md) | Drive field devices (code) |
| [G02](./G02_wifi_mqtt_panel.md) | Cloud panel |
| [G03](./G03_ble_local.md) | BLE / Mesh |
| [G04](./G04_eth_rs485_gateway.md) | ETH + RS485 |
| [G05](./G05_full_fusion.md) | Multi-entry fusion |
| [G07](../zh/G07_theme_parity_checklist.md) | Theme parity (ZH) |

## Reference (open as needed)

[Overview](./01_overview.md) · [Build](./02_build.md) · [Boot](./03_boot.md) · [Wi-Fi](./04_wifi.md) · [MQTT](./05_mqtt.md) · [Bluetooth](./06_bt.md) · [Ethernet](./07_eth.md) · [Backlight](./08_backlight.md) · [Beep](./09_beep.md) · [RS485](./10_gpio_rs485.md) · [Modbus](./11_modbus.md) · [Coexist](./12_coexist.md) · [Low power](./13_low_power.md) · [GUI task](./14_gui_task.md) · [Hub](./15_hub.md) · [Icons](./16_icons.md) · [Health](./17_health.md) · [Kconfig](./18_kconfig.md) · [Control map](./19_control_map.md) · [FAQ](./20_faq.md) · [Headers](./A_headers.md)
