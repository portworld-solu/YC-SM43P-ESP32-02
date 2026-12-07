# 0. 二次开发怎么开始？

拿到的是 **YC-S3-02 Hub SDK**（GitHub `main`），不是第一代 `YC-SM43P-ESP32-S3`，也不是网关分支 `product/zb-gw`。

> 想用 LVGL 屏控 + RS485/Modbus 控设备：从哪改、怎么串起来？

仓库地图：[文档总入口](../../README.md) · [分支](../../BRANCHES.md) · [引脚](../../BOARD_PINOUT.md)

---

## 1. 心智模型

本工程是「**屏上状态机 + 多种控制通道**」：

```text
                    ┌─────────────┐
  触摸 / 主题 UI ──►│  hub_model  │◄── MQTT / BLE / 自研任务
                    └──────┬──────┘
                           │ hub_ui_refresh()
                           ▼
                      LVGL 界面
                           │
              （可选）业务桥接任务
                           ▼
              app_rs485 / app_modbus_* ──► 现场设备
```

本板额外约束：**UART0 经 GT4157 在 RS485 与 Zigbee 之间二选一**（默认 485）。见 [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)、[第 21 章](./21_als_zigbee_rtc.md)。

| 你要改的东西 | 改哪里 | 不要改哪里 |
|--------------|--------|------------|
| 界面配色/布局 | `ui/themes/<主题>/` | 把样式散改到无关模块 |
| 房间开关语义 | `hub_model_*` API | 私自另造一套状态 |
| 总线读写 | `main/app/app_rs485*` / `app_modbus*` | 在 LVGL 回调里阻塞读串口 |
| UART0 路由 | `board_uart0_claim_rs485` / `claim_zigbee` | 485 与 Zigbee 同时占用 UART0 |
| 开机流程 | `main/main.c` | 打乱 NVS→显示→网络 顺序 |
| 板级 / Wi‑Fi / BT | `components/board_bsp|als|zigbee|rtc|cloud_wifi|bt_ctrl` | 无必要地复制一套初始化 |

```c
#include "app_api.h"     /* RS485 / Modbus / 蜂鸣 / 共存 + board_api */
#include "hub_model.h"
#include "hub_ui.h"
#include "gui_task.h"
```

---

## 2. 推荐学习路径

| 阶段 | 目标 | 文档 |
|------|------|------|
| Day 0 | 编译烧录，确认图标与触摸 | [环境与编译](./02_build.md) · [user_notes 01](../../user_notes/SM43P-ESP32/zh/01_Flash程序烧录方式_直接烧录.md) |
| Day 1 | 只改主题配色 / 一个按钮 toast | [Hub 模型与 UI](./15_hub.md) |
| Day 2 | 跨线程改 label | [跨线程 GUI](./14_gui_task.md) |
| Day 3 | 跑通 RS485（确认 mux 在 485） | [GPIO_OUT / RS485](./10_gpio_rs485.md) · [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md) |
| Day 4 | Modbus 读保持寄存器 | [Modbus RTU](./11_modbus.md) |
| Day 5 | **LVGL 按钮 → Modbus 写** | [G01](./guides/G01_modbus_rs485_lvgl.md) |
| Day 6+ | 选融合方向，或 ALS / Zigbee probe | [G00](./guides/G00_directions.md) · [第 21 章](./21_als_zigbee_rtc.md) |

---

## 3. 三种合法改法

### 方式 A — 只改 UI / 主题

1. `main/app_ui_theme_select.h` 选主题  
2. 改 `ui/themes/<id>/palette.c`、`theme_local.c`、`pages_*.c`  
3. 回调里只调 `hub_model_*` + `hub_ui_refresh()`  

### 方式 B — UI + 总线桥接（最常见）

1. 确认 `APP_ENABLE_RS485`，UART0 走 485（出厂已 `board_uart0_claim_rs485()`）  
2. 编辑点表 `main/app/app_modbus_map_config.h`  
3. `main.c` 已在 `gui_task_init()` 后 `app_bus_bridge_start()`；主题只调 `hub_model_*` → `hub_ui_refresh` → `app_bus_bridge_notify_widget(room, slot)`  

完整步骤：[G01](./guides/G01_modbus_rs485_lvgl.md)。

### 方式 C — 多通道融合

触摸、巴法 MQTT、BLE、RS485 回读都改同一 `hub_model`，然后刷新 UI。见 [控制通路](./19_control_map.md) 与 [G00](./guides/G00_directions.md)。

---

## 4. 绝对不要做

1. 在 LVGL 回调里 `while` 等 Modbus / Zigbee UART  
2. 绕过 `hub_model` 只改 LVGL label  
3. 重复 `esp_wifi_init` / 自己再起一套显示驱动  
4. 把 `product/zb-gw` 或 `product/efc` merge 进 `main`  
5. 依赖测试台 `ui_testbench_*` / `frame_*`（不是本仓 API）

---

## 5. 下一步

- 屏控 RS485 → [G01](./guides/G01_modbus_rs485_lvgl.md)  
- 切到 Zigbee 模组（短时 probe 或占口）→ [HOWTO](../../HOWTO_SWITCH_RS485_ZIGBEE.md)  
- 云中控 → [G02](./guides/G02_wifi_mqtt_panel.md)  
- 其它形态 → [G00](./guides/G00_directions.md)
