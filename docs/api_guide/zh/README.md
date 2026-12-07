# Customer SDK API 手册（YC-S3-02）

本工程二次开发 API + 场景指南。English：[../en/README.md](../en/README.md)

仓库文档总入口：[../../README.md](../../README.md)

---

## 从这里开始

1. [**0. 二次开发怎么开始？**](./00_secondary_dev.md) — 心智模型、三种改法、学习路径  
2. [**G00. 可做的产品方向**](./guides/G00_directions.md) — 怎么选  
3. [**G01. Modbus + RS485 + LVGL**](./guides/G01_modbus_rs485_lvgl.md) — 最常见实战  
4. **本板：** [**21. ALS / Zigbee / RTC**](./21_als_zigbee_rtc.md) · [UART0 切换 HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)  
5. 函数表：[**DEV_API.md**](../../DEV_API.md)

点表：`main/app/app_modbus_map_config.h` · 桥接：`main/app/app_bus_bridge.c`（已默认启动）  
UART0 **默认 RS485**；与 Zigbee **互斥**。网关整机请用分支 `product/zb-gw`，不要 merge 进 `main`。

---

## 场景指南

| 指南 | 融合技术 |
|------|----------|
| [G00 方向总览](./guides/G00_directions.md) | 选型（含本板 UART0 / 网关分支） |
| [G01 Modbus+RS485+LVGL](./guides/G01_modbus_rs485_lvgl.md) | 屏控现场设备 |
| [G02 Wi-Fi+MQTT+Hub](./guides/G02_wifi_mqtt_panel.md) | 云面板 |
| [G03 BLE/Mesh](./guides/G03_ble_local.md) | 近场控制 |
| [G04 以太网网关](./guides/G04_eth_rs485_gateway.md) | ETH+RS485 |
| [G05 全屋中控](./guides/G05_full_fusion.md) | 多入口融合 |
| [G07 主题对齐清单](./guides/G07_theme_parity_checklist.md) | 以 slate 同步其它主题 |

---

## 技术分章

### 入门

- [概览与分层](./01_overview.md)
- [环境与编译](./02_build.md)
- [启动顺序](./03_boot.md)

### 网络与云

- [Wi-Fi](./04_wifi.md)
- [MQTT（巴法云）](./05_mqtt.md)
- [蓝牙 BLE / Mesh](./06_bt.md)
- [以太网](./07_eth.md)

### 外设与总线

- [背光](./08_backlight.md)
- [蜂鸣器](./09_beep.md)
- [GPIO_OUT / RS485](./10_gpio_rs485.md)
- [Modbus RTU](./11_modbus.md)
- [射频共存](./12_coexist.md)
- [**ALS / Zigbee / RTC（本板）**](./21_als_zigbee_rtc.md)

### 系统

- [低功耗](./13_low_power.md)
- [跨线程 GUI](./14_gui_task.md)
- [健康监控](./17_health.md)

### 界面

- [Hub 模型与 UI](./15_hub.md)
- [图标更换](./16_icons.md)

### 参考

- [Kconfig](./18_kconfig.md)
- [控制通路](./19_control_map.md)
- [FAQ](./20_faq.md)
- [头文件索引](./A_headers.md)
