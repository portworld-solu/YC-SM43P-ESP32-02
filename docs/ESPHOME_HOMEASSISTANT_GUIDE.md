# ESPHome + Home Assistant 与本机（YC-SM43P）对接指南

面向：已有本仓库 **ESP-IDF + LVGL Hub** 固件的 ESP32-S3 智能面板，希望接入 **Home Assistant（HA）**，并理解 **ESPHome** 在整套方案中的位置。

---

## 0. 一句话结论

| 问题 | 结论 |
|------|------|
| 本机能不能整机刷成 ESPHome 并保留现有 480×480 LVGL 中控 UI？ | **基本不行**（ESPHome 不承载本工程的 RGB 面板 + Hub UI + Modbus 桥） |
| 本机能不能进 Home Assistant？ | **可以，推荐走 MQTT（或以太网网关）** |
| ESPHome 用在哪？ | **外围传感器/继电器小板**，与本机通过 HA 或 MQTT 协同 |

**推荐主路径**：继续用本仓库固件做「屏端中控」，把云端从巴法云切到 **本地 MQTT Broker → Home Assistant**；ESPHome 只部署在需要快速加节点的小设备上。

**独立 ESPHome 工程（已建）**：仓库根目录 [`../../esphome_ha/`](../../esphome_ha/) —— 含外围节点 YAML、可选 SM43P 无屏 HA 网关、接入步骤 [`../../esphome_ha/docs/ADOPT.md`](../../esphome_ha/docs/ADOPT.md)。

**屏上要有内容 + HA 操作**：
- 完整 Hub 主题 → `customer_sdk` + `APP_FEATURE_HA_MQTT`（见 COMPLETE_HA_DISPLAY）。
- ESPHome 简化多页控制台 + 现场配网 → `esphome_ha/sm43p_ha_gateway_COMPLETE.yaml` **v3**（Captive Portal，无写死 Wi‑Fi）。

---

## 1. 当前设备能力分析

### 1.1 硬件（SM43P / 395HSD）

| 模块 | 能力 | 对接 HA 时的价值 |
|------|------|------------------|
| ESP32-S3 | Wi‑Fi / BLE | 连局域网、MQTT |
| 480×480 RGB + GT911 | 本地触摸中控 | HA 无法替代的本地 UI |
| CH390 以太网 | 有线联网 | 比 Wi‑Fi 更稳，适合做网关 |
| RS485 / Modbus | 控现场灯/窗帘/继电器 | HA 可间接控制（经本机桥接） |
| AHT20 | 温湿度 | 可作为 HA 传感器实体 |
| NCA9555 + 蜂鸣 / 背光 | 板级 IO | 一般不必暴露给 HA |

### 1.2 软件（本仓库已有）

```text
触摸 / BLE / （现）巴法 MQTT
        │
        ▼
   hub_model（唯一设备态）
        │
        ├──► hub_ui（LVGL 刷新）
        └──► app_bus_bridge → RS485/Modbus → 现场设备
```

要点：

- 状态真相在 `hub_model`，不要在 HA / ESPHome / 屏上各维护一份互相打架的状态。
- 现有 MQTT 客户端是 **巴法云专用**（`wifi_bemfa_client`），不是 HA MQTT Discovery。
- 工程是 **ESP-IDF 5.5 + LVGL 8.4**，不是 ESPHome YAML 工程。

### 1.3 ESPHome 与本工程对比

| 维度 | 本工程（Customer SDK） | ESPHome |
|------|------------------------|---------|
| 开发方式 | C / CMake / menuconfig | YAML 声明式 |
| UI | 完整 LVGL Hub 主题 | 几乎无复杂本地 GUI |
| 本板 RGB + 扩展芯片 | 已完整移植 | 需大量自定义组件，性价比低 |
| Modbus 主站 + 点表桥 | `app_modbus_map` + `app_bus_bridge` | 有组件，但无本机 UI 联动 |
| 进 HA | 需自建 MQTT/API | **原生一等公民** |
| 适合场景 | 屏控中控 / 网关 | 传感器、开关、简单执行器 |

---

## 2. 三种架构（怎么选）

### 方案 A — 推荐：本机固件 + HA MQTT（屏仍是中控）

```text
[本机 LVGL Hub] ←→ MQTT Broker ←→ Home Assistant
       │
       └── RS485/Modbus ──► 灯 / 窗帘 / 空调网关…
[ESPHome 小板] ←→ MQTT / Native API ←→ Home Assistant
```

- **本机**：保留触摸屏、点表、桥接；改/加一个面向 HA 的 MQTT 客户端（或把巴法逻辑改成通用 MQTT + Discovery）。
- **ESPHome**：门磁、人体、额外温湿度、普通继电器等「无屏」节点。
- **HA**：自动化、语音、手机 App、仪表盘的总编排。

适合：你要继续用这块屏做产品中控。

### 方案 B — 本机当「有线/无线网关」，HA 用 Modbus / MQTT 控现场

```text
HA ──(ETH/Wi‑Fi)──► 本机网关服务 ──RS485──► 从站
屏上只做运维/本地应急操作
```

- 对齐文档方向 [G04 以太网网关](./api_guide/zh/guides/G04_eth_rs485_gateway.md)。
- HA 侧可用 **Modbus 集成**（若本机做 TCP Modbus 透传/映射）或仍用 MQTT。

适合：屏不是主操作面，HA Dashboard 才是主 UI。

### 方案 C — 不推荐：本机整机刷 ESPHome

- 会丢掉现有 LVGL Hub、主题、Modbus 点表桥、板级驱动积累。
- 本板引脚被 RGB/触摸/以太网占满，ESPHome 里复刻成本极高。

仅当你 **明确放弃本地大屏 UI**，把这块板降级成「裸 ESP32 传感器」时才考虑。

---

## 3. 程序怎么设计（推荐方案 A）

### 3.1 分层原则

```text
┌─────────────────────────────────────────┐
│ 入口层：触摸 / HA-MQTT / BLE（可选）      │
├─────────────────────────────────────────┤
│ 领域层：hub_model（唯一状态）             │
├─────────────────────────────────────────┤
│ 执行层：app_bus_bridge → Modbus/RS485    │
├─────────────────────────────────────────┤
│ 呈现层：hub_ui / 背光待机                 │
└─────────────────────────────────────────┘
```

规则：

1. HA 下发开关 → 改 `hub_model` → 桥接写总线 → `hub_ui_refresh` → MQTT 回传状态。  
2. 触摸改态 → 同样路径，并 `schedule_sync` 通知 HA。  
3. **禁止**在 LVGL 回调里阻塞 RS485/网络。  
4. 温湿度由 `ui_bg_task` / AHT20 写入 `hub_model`，再周期性 publish 到 HA。

### 3.2 MQTT 主题约定（示例，可按项目改名）

设备 ID 建议：`sm43p_<chip_id后6位>`。

| 方向 | Topic 示例 | Payload 示例 |
|------|------------|--------------|
| HA → 设备 | `homeassistant/sm43p/cmd` | `{"room":0,"slot":1,"on":1}` |
| 设备 → HA | `homeassistant/sm43p/state` | `{"widgets":[...],"temp":26.5,"rh":55}` |
| Discovery | `homeassistant/switch/sm43p_lamp1/config` | HA MQTT Discovery JSON |
| 可用性 | `homeassistant/sm43p/status` | `online` / `offline`（LWT） |

实现落点建议：

- 新建 `wifi_ha_mqtt_client.c`（与 `wifi_bemfa_client` 并列），或改造 bemfa 客户端为可配置 Broker。
- 命令解析后调用与触摸相同的：`app_bus_bridge_notify_widget` / `hub_model_*`。
- 配置项：`MQTT_HOST` / `PORT` / `USER` / `PASS` / `CLIENT_ID`（menuconfig 或 NVS）。

### 3.3 Home Assistant 侧实体映射

| 本机能力 | HA 实体类型 |
|----------|-------------|
| 灯/继电器（hub 开关位） | `switch` 或 `light` |
| 窗帘开合 | `cover` |
| AHT20 温度/湿度 | `sensor` |
| 在线状态 | `binary_sensor` / MQTT LWT |
| 场景一键 | `button` / `script`（HA 自动化触发多路 MQTT） |

### 3.4 ESPHome 节点怎么设计（外围）

可直接使用仓库内工程 **[`esphome_ha/`](../../esphome_ha/)**：

| 文件 | 用途 |
|------|------|
| `devices/node_room_sensor.yaml` | 普通 ESP32：AHT20 + PIR |
| `devices/node_relay.yaml` | 普通 ESP32：四路继电器 |
| `devices/sm43p_ha_gateway.yaml` | SM43P 无屏网关（刷入会替换 LVGL 固件） |

接入步骤：[ADOPT.md](../../esphome_ha/docs/ADOPT.md)。

HA 自动化示例：PIR 触发 → 开继电器；可选再 MQTT 通知仍跑 LVGL 的 SM43P 同步图标。

---

## 4. 基本部署步骤

### 阶段 0 — 准备环境

1. **Home Assistant**  
   - 推荐：HA OS / 容器，与设备同一局域网。  
   - 记下 HA 的 IP，例如 `192.168.1.50`。
2. **MQTT Broker**  
   - 在 HA 中安装插件 **Mosquitto broker**（或用独立 EMQX/Mosquitto）。  
   - 创建用户名密码；记下端口 `1883`（或 `8883` TLS）。
3. **本机开发环境**  
   - ESP-IDF **5.5.x**，目标 `esp32s3`。  
   - 工程目录：`customer_sdk/`。
4. **（可选）ESPHome**  
   - HA 插件「ESPHome」，或 PC 安装 `esphome` CLI。  
   - 仅用于外围小板，**不要**指望直接生成 SM43P 全量固件。

### 阶段 1 — 先让本机按原厂能力跑通

```powershell
cd customer_sdk
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

检查清单：

- [ ] 屏显示正常、触摸可用  
- [ ] Wi‑Fi 或以太网拿到 IP  
- [ ] （若启用）RS485 点表能控从站  
- [ ] AHT20 温湿度有数  

参考：[THEME_SECONDARY_DEV.md](./THEME_SECONDARY_DEV.md)、[G01 Modbus](./api_guide/zh/guides/G01_modbus_rs485_lvgl.md)。

### 阶段 2 — HA 侧装好 MQTT

1. HA → 设置 → 设备与服务 → 添加集成 → **MQTT**，指向 Mosquitto。  
2. 用 MQTT Explorer 或 HA 的「监听」确认 Broker 可达。  
3. 暂不依赖巴法云；本机改连本地 Broker 后再联调。

### 阶段 3 — 本机接 MQTT（最小闭环）

目标：屏上拨一个开关，HA 能看到；HA 拨同一开关，屏与现场设备同步。

建议实施顺序：

1. menuconfig / 配置：Broker IP、账号、Client ID。  
2. 实现或改写 MQTT 客户端：订阅 `cmd`，发布 `state`。  
3. 命令处理复用现有桥接（与 [G02](./api_guide/zh/guides/G02_wifi_mqtt_panel.md) 相同数据流）。  
4. 可选：发布 HA **MQTT Discovery**，实体自动出现在 HA。  
5. 联调：

| 操作 | 期望 |
|------|------|
| 触摸开灯 | Modbus 写成功 + MQTT state=on + HA 变亮 |
| HA 关灯 | 本机收 cmd → hub_model → 写总线 → 屏刷新 |
| 拔网线 | HA 显示 offline（LWT） |

### 阶段 4 — 暴露传感器与健康信息

- 周期（如 30s）publish：`temp` / `rh` / RS485 健康 / Wi‑Fi RSSI。  
- HA 做成卡片：温湿度、设备在线、总线错误计数。

### 阶段 5 — 部署 ESPHome 外围节点

1. HA → ESPHome → New Device → 选普通 ESP32/ESP8266。  
2. 写 YAML（传感器/开关）→ Install（USB 或 OTA）。  
3. 在 HA 中确认实体出现。  
4. 写自动化：ESPHome 事件 ↔ SM43P MQTT 命令（需要时）。

### 阶段 6 — 自动化与仪表盘

示例场景：

- 「回家」：HA 开玄关 ESPHome 灯 + MQTT 通知面板切到客厅页/开灯。  
- 「离开」：全关 switch 实体 + 面板背光降到待机。  
- 「超温」：AHT20 > 阈值 → HA 通知 + 可选 Modbus 开排气。

---

## 5. 最小验收清单

- [ ] HA 与本机同一二层网络（或路由互通）  
- [ ] Mosquitto 用户可从本机 IP 连通  
- [ ] 至少一个开关双向同步（屏 ↔ HA）  
- [ ] 温湿度在 HA 可见  
- [ ] （可选）一块 ESPHome 设备已进 HA  
- [ ] 断网重连后状态能恢复（retain 或上线 snapshot）

---

## 6. 常见坑

| 现象 | 原因 / 处理 |
|------|-------------|
| 想刷 ESPHome 上屏没 UI | 正常；本板 UI 不属于 ESPHome 能力范围 |
| HA 能控、屏不更新 | 只写了总线没改 `hub_model` / 没 `hub_ui_refresh` |
| 屏能控、HA 不变 | 本地改态后未 publish / 未 `schedule_sync` |
| LVGL 卡顿 | 在 UI 回调里做了 Modbus/MQTT 阻塞 |
| 以太网 + Wi‑Fi + BLE 不稳 | 遵循 `app_coexist`；扫描/写总线时暂停冲突外设 |
| 巴法与 HA 双云同时开 | 易状态打架；二选一或以 HA 为唯一云端 |

---

## 7. 推荐落地路线图（工期感）

| 步骤 | 内容 | 大致量级 |
|------|------|----------|
| 1 | 原厂固件烧录验证 | 0.5 天 |
| 2 | HA + Mosquitto | 0.5 天 |
| 3 | 本机通用 MQTT + 1 个开关双向 | 1–3 天 |
| 4 | Discovery + 温湿度 + LWT | 1 天 |
| 5 | 点表批量映射到 HA 实体 | 按设备数量 |
| 6 | ESPHome 外围 1～N 节点 | 每个节点约 0.5 天 |
| 7 | 自动化与仪表盘 | 按场景 |

---

## 8. 相关仓库文档

| 文档 | 用途 |
|------|------|
| [THEME_SECONDARY_DEV.md](./THEME_SECONDARY_DEV.md) | 编译、主题、RS485、巴法 MQTT |
| [api_guide/zh/guides/G00_directions.md](./api_guide/zh/guides/G00_directions.md) | 二次开发方向总览 |
| [api_guide/zh/guides/G01_modbus_rs485_lvgl.md](./api_guide/zh/guides/G01_modbus_rs485_lvgl.md) | 屏控 Modbus |
| [api_guide/zh/guides/G02_wifi_mqtt_panel.md](./api_guide/zh/guides/G02_wifi_mqtt_panel.md) | Wi‑Fi + MQTT 面板（可改 HA） |
| [api_guide/zh/guides/G04_eth_rs485_gateway.md](./api_guide/zh/guides/G04_eth_rs485_gateway.md) | 以太网网关方向 |
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 引脚（勿与 ESPHome 默认板冲突时盲目改） |

---

## 9. 下一步你可以怎么做

1. **只接 HA、保留大屏**：按阶段 2–4 做本地 MQTT（方案 A）。  
2. **先验证自动化**：用一块便宜 ESP32 跑 ESPHome，在 HA 里练自动化，再映射到本机 MQTT。  
3. **需要我改固件**：说明 Broker 地址、要暴露的开关/传感器列表，可在 `cloud_wifi` 旁增加 `wifi_ha_mqtt_client` 与 Discovery。
