# 3. 启动顺序

```c
wifi_management_foundation_init();
app_low_power_init();
bt_management_init(...);          /* 可选 */
app_spiffs_mount();
board_display_start_with_lvgl_cfg(...);
board_uart0_claim_rs485();        /* 本板：UART0 默认 485，勿漏 */
board_ethernet_ch390_init/try_start();  /* CS=GPIO6 */
board_backlight_init();
/* 可选: app_rs485_init(NULL)  — Kconfig APP_RS485_AUTO_INIT */
app_ui_start();
gui_task_init();
wifi_management_start();
bt_management_start();            /* 可选 */
```

显示初始化之后才有 I2C/扩展器，RS485 DE（GPIO_OUT）依赖此顺序。ALS / RTC 与触摸共用 TP I2C，见 [第 21 章](./21_als_zigbee_rtc.md)。

---

[← 环境与编译](./02_build.md) | [目录](./README.md) | [Wi-Fi →](./04_wifi.md)

> 权威定义以头文件与源码为准（`components/*/include`、`main/app/*.h`）。本工程组件均为可编辑源码。
