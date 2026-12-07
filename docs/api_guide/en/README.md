# Customer SDK API Guide (YC-S3-02)

Secondary-development APIs and scenario guides. 中文：[../zh/README.md](../zh/README.md)

Doc map for this repo: [../../README.md](../../README.md)

---

## Start here

1. [**0. Getting started**](./00_secondary_dev.md)  
2. [**G00. Product directions**](./guides/G00_directions.md)  
3. [**G01. Modbus + RS485 + LVGL**](./guides/G01_modbus_rs485_lvgl.md)  
4. **This board:** [**21. ALS / Zigbee / RTC**](./21_als_zigbee_rtc.md) · [UART0 mux HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)  
5. API table: [**DEV_API.md**](../../DEV_API.md)

Map: `main/app/app_modbus_map_config.h` · Bridge: `main/app/app_bus_bridge.c` (started by default).  
UART0 defaults to **RS485** and is exclusive with Zigbee. Gateway firmware is branch `product/zb-gw` — do not merge it into `main`.

---

## Scenario guides

| Guide | Focus |
|-------|--------|
| [G00 Directions](./guides/G00_directions.md) | Pick a product shape (incl. UART0 mux / gateway branch) |
| [G01 Modbus+RS485+LVGL](./guides/G01_modbus_rs485_lvgl.md) | Drive field devices from the panel |
| [G02 Wi-Fi+MQTT+Hub](./guides/G02_wifi_mqtt_panel.md) | Cloud panel |
| [G03 BLE/Mesh](./guides/G03_ble_local.md) | Near-field control |
| [G04 Ethernet gateway](./guides/G04_eth_rs485_gateway.md) | ETH + RS485 |
| [G05 Whole-home hub](./guides/G05_full_fusion.md) | Multi-entry fusion |
| [G07 Theme parity (ZH)](../zh/guides/G07_theme_parity_checklist.md) | Align other themes to slate |

---

## Technical chapters

### Getting started

- [Overview & layers](./01_overview.md)
- [Environment & build](./02_build.md)
- [Boot order](./03_boot.md)

### Network & cloud

- [Wi-Fi](./04_wifi.md)
- [MQTT (Bemfa)](./05_mqtt.md)
- [Bluetooth BLE / Mesh](./06_bt.md)
- [Ethernet](./07_eth.md)

### Peripherals & bus

- [Backlight](./08_backlight.md)
- [Buzzer](./09_beep.md)
- [GPIO_OUT / RS485](./10_gpio_rs485.md)
- [Modbus RTU](./11_modbus.md)
- [RF coexistence](./12_coexist.md)
- [**ALS / Zigbee / RTC (this board)**](./21_als_zigbee_rtc.md)

### System

- [Low power](./13_low_power.md)
- [Cross-thread GUI](./14_gui_task.md)
- [Health monitor](./17_health.md)

### UI

- [Hub model & UI](./15_hub.md)
- [Icons](./16_icons.md)

### Reference

- [Kconfig](./18_kconfig.md)
- [Control map](./19_control_map.md)
- [FAQ](./20_faq.md)
- [Header index](./A_headers.md)
