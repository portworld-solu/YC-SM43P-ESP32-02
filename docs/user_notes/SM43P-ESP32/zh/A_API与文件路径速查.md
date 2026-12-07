# A、API 与文件路径速查

> 状态：骨架 · 附录；给开发查阅，不当开箱第一篇

---

## 一、准备

1、工程根：`customer_sdk/`  
2、统一入口：`#include "app_api.h"`  
3、状态机：`#include "hub_model.h"`  

---

## 二、打开位置（头文件地图）

| 需求 | 头文件 / 路径 |
|------|----------------|
| 开放外设总入口 | `main/app/app_api.h` |
| RS485 | `main/app/app_rs485.h` |
| UART0 Zigbee↔RS485 切换 | `board_uart_mux.h` · 手册 `docs/HOWTO_SWITCH_RS485_ZIGBEE.md` |
| Modbus | `main/app/app_modbus_rtu.h` |
| Modbus 点表种子（★编译） | `main/app/app_modbus_map_config.h` |
| 点表 API / NVS | `main/app/app_modbus_map.h` |
| 屏上改点表 | 房间编辑 → **MB** / 添加控件自动默认 |
| UI↔总线桥 | `main/app/app_bus_bridge.h` |
| 蜂鸣 | `main/app/app_beep.h`（或经 app_api） |
| 共存 | `main/app/app_coexist.h` |
| Hub 状态 | `components/hub_core/include/hub_model.h` |
| 跨线程 GUI | `gui_task.h`（经公开 include） |
| 温湿度校准宏 | `main/board/aht20_calib.h` |
| 温湿度 UI 补偿 | `main/hub_ui/features/hub_climate_offset.h` |
| 主题选择 | `main/app_ui_theme_select.h` |
| 总线精简参考（可选） | `main/app/examples/app_bus_bridge_example.c`（产品已用集成桥接） |
| UI 壳层（分区） | `main/hub_ui/{core,pages,features,stubs}/` — 见 `main/STRUCTURE.md` |
| 主题源码 | `ui/themes/<id>/` |
| 图标资源 | `spiffs_image/icons/` |

---

## 三、详细操作（怎么查、怎么用）

### 1、改设备态（正确）

1、`hub_model_*` 写状态  
2、`hub_ui_refresh()` 或经 `gui_task_post_lvgl` 刷新  

### 2、总线读写（正确）

1、改点表：`app_modbus_map_config.h`（按 room/slot）  
2、UI 回调：`hub_model_*` + `app_bus_bridge_notify_widget`（入队）  
3、阻塞读写只在桥接任务内：`app_rs485_*` / `app_modbus_*`  
4、禁止在 LVGL 事件回调里长时间阻塞  

### 3、线程对照

| 线程 | 允许 | 禁止 |
|------|------|------|
| LVGL / 按钮回调 | model、refresh、QueueSend | 长阻塞 modbus/read |
| 总线任务 | rs485 / modbus | 直接 `lv_*` |

### 4、成功判据

- `#include` 路径真实存在  
- 未引用 `ui_testbench_*`  
- 未臆造未公开 GPIO 宏  

---

## 四、特殊情况

### 1、链接缺符号

- 方法1：确认包含对应公开头（如 `board_io_expander.h`）且组件已编入  
- 方法2：对照 `A_headers.md`，勿臆造未声明符号  

### 2、AI 生成了错误 API

- 方法1：置顶 `docs/api_guide/zh/AI_CONTEXT.md`  
- 方法2：对照本附录与 `A_headers.md`  

---

## （可选）相关仓库文档

- `docs/api_guide/zh/A_headers.md`
- `docs/api_guide/zh/AI_CONTEXT.md`
- `docs/api_guide/zh/AI_DEV.md`
