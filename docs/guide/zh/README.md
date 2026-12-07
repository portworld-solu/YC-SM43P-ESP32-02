# 二次开发手册（中文）

English：[../en/README.md](../en/README.md) · 总入口：[../../README.md](../../README.md)

现场 SOP：[../../sop/README.md](../../sop/README.md)

## 先读这些

1. [**0. 二次开发怎么开始**](./00_secondary_dev.md)
2. [**G00. 产品方向**](./G00_directions.md)
3. [**G01. Modbus + RS485 + LVGL**](./G01_modbus_rs485_lvgl.md) — 代码；接线与点表跟做见 [sop 07](../../sop/zh/07_用屏控RS485设备.md)
4. [**21. ALS / Zigbee / RTC**](./21_als_zigbee_rtc.md) · [UART0 HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)
5. 函数表：[DEV_API.md](../../DEV_API.md)

UART0 **默认 RS485**，与 Zigbee **互斥**。网关整机用分支 `product/zb-gw`，不要 merge 进 `main`。

## 场景指南

| 指南 | 用途 |
|------|------|
| [G00](./G00_directions.md) | 选型（含 UART0 / 网关分支） |
| [G01](./G01_modbus_rs485_lvgl.md) | 屏控现场设备（代码） |
| [G02](./G02_wifi_mqtt_panel.md) | 云面板 |
| [G03](./G03_ble_local.md) | 近场 BLE |
| [G04](./G04_eth_rs485_gateway.md) | ETH + RS485 |
| [G05](./G05_full_fusion.md) | 多入口融合 |
| [G07](./G07_theme_parity_checklist.md) | 主题对齐（换皮跟做见 [sop 06](../../sop/zh/06_操作界面修改_换皮.md)） |

## 查阅（按需打开，不是阅读顺序）

[概览](./01_overview.md) · [编译](./02_build.md) · [启动](./03_boot.md) · [Wi-Fi](./04_wifi.md) · [MQTT](./05_mqtt.md) · [蓝牙](./06_bt.md) · [以太网](./07_eth.md) · [背光](./08_backlight.md) · [蜂鸣](./09_beep.md) · [RS485](./10_gpio_rs485.md) · [Modbus](./11_modbus.md) · [共存](./12_coexist.md) · [低功耗](./13_low_power.md) · [GUI 线程](./14_gui_task.md) · [Hub](./15_hub.md) · [图标](./16_icons.md) · [健康](./17_health.md) · [Kconfig](./18_kconfig.md) · [控制通路](./19_control_map.md) · [FAQ](./20_faq.md) · [头文件](./A_headers.md)
