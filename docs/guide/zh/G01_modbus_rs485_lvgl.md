# G01. 场景详解：Modbus + RS485 + LVGL 控设备

> **目标：** 在本工程上，用触摸 UI 控制 RS485 总线上的 Modbus 从站（灯 / 窗帘 / 继电器等）。  
> **读者：** 已能 `idf.py flash`，不清楚「按钮点下去之后代码该往哪写」。

---

## 1. 数据流（先看懂再写代码）

```text
┌──────────────┐     ① 改模型      ┌────────────┐
│ LVGL 按钮回调 │ ───────────────► │ hub_model  │
└──────┬───────┘                   └─────┬──────┘
       │ ② 投递意图（非阻塞）              │ ③ hub_ui_refresh()
       ▼                                 ▼
┌──────────────┐                   ┌────────────┐
│ FreeRTOS 队列 │                   │  屏幕刷新   │
└──────┬───────┘                   └────────────┘
       │ ④ 总线任务取出
       ▼
┌──────────────┐  ⑤ DE+UART   ┌────────────┐
│ app_modbus_* │ ───────────► │ RS485 从站  │
└──────┬───────┘              └────────────┘
       │ ⑥ 成功/失败
       ▼
  app_beep / update_hub_health /（可选）MQTT sync
```

**关键：①② 在 LVGL 线程只做「改模型 + 入队」；⑤ 必须在独立任务。**

---

## 2. 硬件与 Kconfig 准备

### 2.1 默认引脚（WithTheWind 验证值）

| 信号 | 默认 |
|------|------|
| UART | UART0 |
| TX / RX | GPIO43 / GPIO44 |
| DE/RE | 扩展器 GPIO_OUT（高=发送） |
| 波特率 | 115200 8N1 |

量产前请向硬件供应商确认；可用 `app_rs485_config_t` 改口。

### 2.2 控制台冲突

若 `sdkconfig` 仍是 `CONFIG_ESP_CONSOLE_UART_NUM=0`，与 RS485 争用。二选一：

1. menuconfig → 控制台改为 **USB Serial/JTAG**（推荐，与测试验证一致）  
2. 或 `app_rs485_config_t` 改用 `UART_NUM_1` + 其它 TX/RX

### 2.3 menuconfig

```
Secondary-dev peripherals
  [*] APP_ENABLE_RS485
  [ ] APP_RS485_AUTO_INIT     ← 建议先手动 init，确认无冲突再打开
```

---

## 3. 分步实现

### 步骤 A — 确认总线通（无 UI）

在 `app_main` 显示初始化之后临时加：

```c
#include "app_api.h"

app_rs485_init(NULL);
uint16_t reg = 0;
esp_err_t e = app_modbus_read_holding(0x01, 0x0000, 1, &reg, 1, 800);
ESP_LOGI("demo", "modbus read: %s val=%u", esp_err_to_name(e), reg);
```

串口日志成功后再接 UI。失败排查：DE 极性、A/B、从站地址、波特率、是否与控制台冲突。

### 步骤 B — 用产品已集成的点表 + 桥接（推荐）

工程已包含：

| 文件 | 作用 |
|------|------|
| `main/app/app_modbus_map_config.h` | ★ 客户编辑：按房间+槽位绑定从站/地址/编码 |
| `main/app/app_modbus_map.c` | encode / apply_reg |
| `main/app/app_bus_bridge.c` | 写队列 + 周期 poll 回读 |
| `main/main.c` | `gui_task_init()` 后 `app_bus_bridge_start()` |
| `hub_room_ui.c` | 控件回调末尾 `app_bus_bridge_notify_widget(room, slot)` |

**你通常只需改点表并烧录**，不必再复制 example。

#### 点表一行（摘自 config）

```c
{
    .enabled = true,
    .room = 0, .slot = 0,
    .type = HUB_W_ONOFF,
    .slave = 1,
    .wr_addr = 0x0000, .rd_addr = 0x0000,
    .poll = true,
    .encode = APP_MB_ENC_ONOFF,
    .on_val = 1, .off_val = 0,
    .scale_num = 1, .scale_den = 1, .offset = 0,
},
```

- `APP_MB_ENC_ONOFF`：`w->on` ↔ `on_val` / `off_val`  
- `APP_MB_ENC_LEVEL`：`reg = level * num / den + offset`（调光/窗帘等）  
- `poll = true`：后台 FC03 → `app_modbus_map_apply_reg` → `hub_ui_refresh`  

#### 回调侧（已接，自定义主题时照抄）

```c
hub_model_toggle_widget(room, slot);
hub_ui_refresh();
app_beep_click_if_enabled();
(void)app_bus_bridge_notify_widget(room, slot); /* 无点表行则 no-op */
```

**不要**在 LVGL 回调里调用 `app_modbus_write_single`。

#### 旁路写一笔

```c
app_bus_bridge_post_write(1, 0x0000, 1);
```

#### 回读节奏

```c
app_bus_bridge_set_poll_ms(2000);
app_bus_bridge_set_poll_enable(true);
```

精简参考实现仍保留在 `main/app/examples/app_bus_bridge_example.c`（无点表、无 poll）。

### 步骤 C — 与 MQTT 融合（可选）

本地写成功后可同步云端；云端下发时同样 `app_bus_bridge_notify_widget` 或 `post_write`，保证「手机 / 屏 / 总线」一致。

---

## 4. 寄存器映射表示例（请按设备手册改）

| Hub widget | room,slot | 从站 | 功能码 | 地址 | 值含义 |
|------------|-----------|------|--------|------|--------|
| 客厅灯 ONOFF | 0,0 | 1 | 06/03 | 0x0000 | 0=关 1=开 |
| 调光 DIMMER | 0,1 | 1 | 06/03 | 0x0001 | 0–100 |
| 窗帘 CURTAIN | 1,0 | 2 | 06/03 | 0x0010 | 0–100% |

完整可编辑表：`main/app/app_modbus_map_config.h`。

---

## 5. 验收清单

- [ ] 无 UI 时 `read_holding` 成功  
- [ ] 点表 `(room,slot)` 与屏上控件一致  
- [ ] 触摸开关，从站可见写帧  
- [ ] 触摸过程不卡顿（总线在独立任务）  
- [ ] `poll=true` 时，现场改从站后屏状态跟上  
- [ ] 拔掉总线后 toast / 健康度下降  

---

## 6. 相关 API 速查

| 需求 | API |
|------|-----|
| 初始化总线 | `app_rs485_init` |
| 写寄存器 | `app_modbus_write_single`（仅总线任务内） |
| 读寄存器 | `app_modbus_read_holding`（仅总线任务内） |
| 点表查找/编解码 | `app_modbus_map_find` / `encode` / `apply_reg` |
| UI→总线 | `app_bus_bridge_notify_widget` |
| 旁路写 | `app_bus_bridge_post_write` |
| 回读开关 | `app_bus_bridge_set_poll_*` |
| 改屏上设备态 | `hub_model_toggle_widget` / `set_widget_level` |
| 刷新界面 | `hub_ui_refresh` 或 `gui_task_post_lvgl` |

技术细节：[RS485](./10_gpio_rs485.md) · [Modbus](./11_modbus.md) · [Hub](./15_hub.md) · [gui_task](./14_gui_task.md)

点表：`main/app/app_modbus_map_config.h`。接线见 [BOARD_PINOUT.md](../../BOARD_PINOUT.md)。
