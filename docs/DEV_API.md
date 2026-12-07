# YC-S3-02 开发 API 全集

面向二次开发 / 联调。对应 `esp32_s3_frame/docs/API.md` 的能力，命名统一为 `board_*` / `app_*`（本仓无 `frame_init`）。

**入口头文件**

```c
#include "app_api.h"    /* 开放层：RS485/Modbus/自检/共存 + board_api */
#include "board_api.h"  /* 仅板级外设也可单独包含 */
```

权威定义以头文件为准。板级引脚见 [BOARD_PINOUT.md](./BOARD_PINOUT.md)。

---

## 1. 组件与职责

| 层 | 路径 | 头文件 |
|----|------|--------|
| 板 BSP | `components/board_bsp` | `withthewind_board_lvgl_init.h` · `board_io_expander.h` · `board_ethernet_ch390.h` · **`board_eth.h`** |
| ALS/IR | `components/board_als` | `board_als.h` |
| Zigbee | `components/board_zigbee` | `board_uart_mux.h` · `board_zigbee.h` |
| RTC | `components/board_rtc` | `board_rtc.h` |
| 开放层 | `main/app` | `app_*.h` · **`app_board_test.h`** |
| Hub / 云 / BT | `hub_core` / `cloud_wifi` / `bt_ctrl` | `hub_model.h` · `wifi_management.h` · `bt_management.h` |

---

## 2. 板级基础

### 2.1 显示 / 背光 / 蜂鸣 — `withthewind_board_lvgl_init.h`

| API | 说明 |
|-----|------|
| `board_display_start_with_lvgl_cfg()` | 显示+触摸+扩展器 |
| `board_i2c_get_handle()` | TP I2C 总线 |
| `board_backlight_init/set/on/off` | GPIO4 LEDC |
| `board_beep_set` | 或用 `app_beep_pulse()` |

### 2.2 NCA9555 — `board_io_expander.h`

| API | 说明 |
|-----|------|
| `board_io_expander_init` / `get` | 初始化 |
| `board_io_expander_ch390_int_get` | INT@P0.5 |
| `board_io_expander_ch390_reset_pulse` | RST |
| `board_io_expander_uart_mux_set/get` | GT4157（底层；产品优先 `board_uart0_*`） |
| `board_io_expander_zigbee_power` / `reset_pulse` / `pa00_set` | Zigbee 电源脚 |
| `board_io_expander_light_int_high` | ALS INT |
| `board_io_expander_beep_set` / `gpio_out_set` | 蜂鸣 / DE |
| `board_tp_i2c_lock` / `exclusive_acquire` | 与 GT911/ALS 共享总线 |

---

## 3. 网络

### 3.1 以太网高层 — `board_eth.h`（推荐）

对齐测试框架 `frame_ethernet_*`：

| API | 说明 |
|-----|------|
| `board_eth_init` / **`board_eth_ensure_init`** | 幂等启动（含堆/共存） |
| `board_eth_clear_init_backoff` | 清失败退避后重试 |
| `board_eth_init_hint` | 可读失败原因（如 CS=GPIO6） |
| `board_eth_is_ready` / `is_started` | 状态 |
| `board_eth_get_link_info` | PHY 速率 |
| `board_eth_speed_test_start/busy/done/get` | 后台吞吐测 |
| `board_eth_on_radios_up` | WiFi/BLE 起来后解除暂停 |

底层：`board_ethernet_ch390.h`（驱动安装 / pause / get_ip）。

### 3.2 Wi‑Fi / BT / 共存

| 头文件 | 要点 |
|--------|------|
| `wifi_management.h` | STA 扫描/连接 |
| `wifi_bemfa_client.h` / `wifi_ha_mqtt_client.h` | MQTT |
| `bt_management.h` | BLE / Mesh |
| `app_coexist.h` | `before_ble_scan` / `before_ethernet_work` / RS485 burst 时 pause ETH |

---

## 4. 传感器与 UART

### 4.1 ALS / 红外接近 — `board_als.h`

| API | 说明 |
|-----|------|
| `board_als_init` / `probe` / `ready` | 探测 |
| `board_als_scan_bus` | 安全扫 TP 总线 |
| `board_als_read` | lux / PS / ir_dist_cm |
| `board_als_int_high` / `int_toggle_test` | Light_INT |
| `board_als_proximity_arm` | 接近测 |
| `board_als_ir_blink` / `ir_flash_visible` | IR 自检（芯片相关） |

### 4.1b Zigbee 网关（产品路径）— `app_zigbee_gw.h` · `app_zigbee_map.h` · `app_bus_bridge.h`

**完整功能 / 入网 SOP / 踩坑**：见 [ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md)。

| API | 说明 |
|-----|------|
| `app_zigbee_gw_start` / `open_uart` | claim UART0；自动探测 ASH/EZSP 或知易 `0xFE`；RX 任务 |
| `app_bus_bridge_notify_widget` | UI 控件变更 → 按点表发 Zigbee（勿在 LVGL 回调里直调 gw） |
| `app_bus_bridge_permit_join` / `discover` / `bind` / `bind_device` | 入网 / 刷新 / 绑槽位 / 分类并分房 |
| `app_zigbee_gw_ctrl_onoff/level/color_*` | ZCL 控制；`ep=0` 整机扇出 |
| `app_zigbee_classify` / `map_rebuild_model` | HA device_id → 控件类型；map → hub_model |
| `hub_build_zigbee` / `hub_home_fill_visible_rooms` | 组网页；首页只画有设备房间 |

产品默认：`CONFIG_APP_ENABLE_ZIGBEE_GW=y`，RS485 关闭（UART0 互斥）。  
本板模组默认 **EmberZNet NCP（ASH/EZSP）**；若刷知易 Host 则走 `0xFE`。PC 知易工具与本板通常不是同一张网。

### 4.2 UART0 mux / Zigbee — `board_uart_mux.h` · `board_zigbee.h`

| API | 说明 |
|-----|------|
| `board_uart0_set_route` / `claim_zigbee` / `claim_rs485` | 路由（互斥） |
| `board_uart0_set_route_callback` | RS485 暂停通知 |
| `board_zigbee_probe` | 多波特率 AT 探测（中性；产品网关以 `app_zigbee_gw_start` 为准） |

### 4.3 RTC — `board_rtc.h`

| API | 说明 |
|-----|------|
| `board_rtc_init` / `is_available` | HYM8563 |
| `board_rtc_get_snapshot` | 非阻塞快照（UI 安全） |
| `board_rtc_set_time` / `sync_system_time` | 校时 |
| `board_rtc_format_clock/datetime` | 格式化 |
| `board_rtc_pause_i2c` | 给 ALS 让路 |

### 4.4 AHT20 — `aht20.h`

| API | 说明 |
|-----|------|
| `aht20_init` / `read` / `read_raw` | 温湿度 |
| `aht20_pause_i2c` | ALS 占用时暂停 |

---

## 5. 总线与 Hub（开放层）

| 头文件 | API 摘要 |
|--------|----------|
| `app_rs485.h` | init / write / read / transact / **set_suspended** |
| `app_modbus_rtu.h` | RTU 读写 |
| `app_modbus_map.h` + `app_modbus_map_config.h` | 点表 |
| `app_bus_bridge.h` | UI ↔ Modbus |
| `app_gpio_out.h` | DE / GPIO_OUT |
| `app_beep.h` | `app_beep_pulse` |
| `hub_model.h` | 设备/房间状态机 |
| `gui_task.h` | 跨线程投递 LVGL |

**红线：** 勿在 LVGL 回调里阻塞 RS485 / Modbus / ALS I2C / Zigbee AT。

---

## 6. 板级自检（对齐测试台 TB_RUN_*）— `app_board_test.h`

| ID | 对应测试台 | 说明 |
|----|------------|------|
| `APP_BOARD_TEST_BACKLIGHT` | TB_RUN_BACKLIGHT | 亮度台阶 |
| `APP_BOARD_TEST_BEEP` | TB_RUN_BEEP | 蜂鸣 |
| `APP_BOARD_TEST_ALS_SCAN/READ/IR` | TB_RUN_ALS_* | 光感/红外 |
| `APP_BOARD_TEST_ZIGBEE` | TB_RUN_ZIGBEE | AT 探测后回 RS485 |
| `APP_BOARD_TEST_ETH` / `ETH_SPEED` | TB_RUN_ETHERNET | 链路 / 测速 |
| `APP_BOARD_TEST_RS485` | TB_RUN_RS485 | 探测帧 |
| `APP_BOARD_TEST_RTC` | — | 时钟快照 |
| `APP_BOARD_TEST_GPIO_OUT` | TB_RUN_GPIO_OUT | DE 脉冲 |

```c
#include "app_api.h"

app_board_test_result_t r;
esp_err_t err = app_board_test_run(APP_BOARD_TEST_ALS_READ, &r);
app_board_test_log_result(&r);

/* 异步网速：先 start，再轮询 */
(void)app_board_test_run(APP_BOARD_TEST_ETH_SPEED, &r);
while (board_eth_speed_test_busy()) { vTaskDelay(pdMS_TO_TICKS(100)); }
board_eth_speed_result_t spd;
board_eth_speed_test_get(&spd);
```

示例：`main/app/examples/app_board_test_example.c`（参考，默认不编进固件）。

---

## 7. 启动顺序（本工程）

```text
NVS/WiFi foundation → 显示/触摸 → board_eth_ensure_init
 → 背光 → board_rtc_init → claim_rs485 → board_als_init
 → RS485 + uart0 回调 → Hub UI → bus_bridge → WiFi/BT
 → board_eth_on_radios_up
```

---

## 8. Kconfig 速查

| 选项 | 默认（yc_s3_02） |
|------|------------------|
| `BOARD_ETH_CH390_SPI_CS_PIN` | 6 |
| `BOARD_ETH_CH390_INT_VIA_IO_EXPANDER` | y |
| `APP_ENABLE_ALS` / `ZIGBEE` / `RTC` | y |

预设文件：`config/sdkconfig.board.yc_s3_02.defaults`。
