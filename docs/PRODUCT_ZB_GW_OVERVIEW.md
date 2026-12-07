# YC-S3-02 Zigbee 网关产品工程说明

本文梳理 `customer_sdk_yc_s3_02_zb_gw` 相对中性 SDK `customer_sdk_yc_s3_02` 的定位、差异、已做修改与使用边界，并说明 **Zigbee 在本工程中如何工作**（角色、上电、入网、控制、传感、持久化、线程模型）。

| 配套文档 | 用途 |
|----------|------|
| [ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md) | 入网 SOP、设备分类、踩坑表、稳定性红线 |
| [ANALYSIS_OPTIMIZATION.md](./ANALYSIS_OPTIMIZATION.md) | 协议演进与实验记录 |
| [DEV_API.md](./DEV_API.md) | API 全集 |
| [AGENTS.md](../AGENTS.md) | 实现硬规则 |

---

## 1. 工程定位

| 项 | 说明 |
|----|------|
| 产品形态 | 屏中控（ESP32-S3 + LVGL Hub）+ 板上 ZYZBP008 Zigbee 协调器 |
| 来源 | 从中性 SDK **整树复制后独立演进**（见根目录 `PROJECT_ORIGIN.txt`） |
| 核心替换 | 默认传输层由 **RS485 / Modbus** 改为 **Zigbee Host（ASH/EZSP，可回落知易 0xFE）** |
| 硬约束 | UART0 上 RS485 与 Zigbee **互斥**；本产品 **永久占用 UART0 → Zigbee** |
| 合回策略 | **禁止**把本工程的 Zigbee 网关默认配置 / 产品行为合回中性树 |

仓库关系：

```text
customer_sdk/                 ← 旧板 SM43P 中性 SDK（更早）
customer_sdk_yc_s3_02/        ← YC-S3-02 中性：RS485/Modbus 为主，Zigbee 仅短时 probe
customer_sdk_yc_s3_02_zb_gw/  ← 本工程：Zigbee 网关产品路径（本文）
```

---

## 2. 与中性软件的本质区别

### 2.1 一句话

中性 SDK 是「**开放二次开发底板**」（总线可切 RS485 / 短测 Zigbee）；本工程是「**出厂即 Zigbee 网关**」的产品固件。

### 2.2 对照表

| 维度 | 中性 `customer_sdk_yc_s3_02` | 本工程 `_zb_gw` |
|------|------------------------------|----------------|
| 默认总线 | RS485 + Modbus 点表 | Zigbee 协调器 Host |
| Kconfig | `CONFIG_APP_ENABLE_RS485=y`；无网关 Host 栈 | `CONFIG_APP_ENABLE_ZIGBEE_GW=y`；`# CONFIG_APP_ENABLE_RS485 is not set` |
| UART0 上电 | `board_uart0_claim_rs485()` | `board_uart0_claim_zigbee()` |
| Console | USB Serial/JTAG（双方相同，释放 UART0） | 同左 |
| Zigbee 能力 | `board_zigbee` 探测 / mux；**无**完整入网控制栈 | 完整 Host：建网、开窗、设备表、ZCL、map、情景 |
| `app_bus_bridge` | 偏 Modbus/RS485 桥（体量小） | Zigbee 写队列 / permit / 轮询 / 绑定（显著加厚） |
| Hub 演示控件 | 可有 Demo 房间控件 | **无 Demo**；仅 map 绑定生成控件 |
| 房间 UI | 通用房间页 | 空房隐藏；组网页 `hub_zb_ui`；传感器只读控件 |
| 点表持久化 | Modbus map NVS 可选 | `CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS=y` + 主机设备表 `zb_gw/devs` |
| 专属文档 | 板级适配 / 引脚 / 通用 API | 另增 `ZIGBEE_GUIDE.md`、`PRODUCT_ZB_GW_OVERVIEW.md`（本文） |
| 整包交付 | 常规 `idf.py flash` | 可另产出 `release/*_full_16MB.bin` 整片镜像 |

### 2.3 共享能力（未分叉的部分）

以下仍与中性 SDK **同源复用**，一般不必为产品路径单独维护两套：

- 板级：`board_bsp`（RGB / GT911 / NCA9555 / CH390 / 背光）
- 传感：`board_als`、板载 AHT20 校准
- 云端：`cloud_wifi`（STA / HA MQTT）、可选 BLE
- UI 主题包：`ui/themes/*`、Hub 导航 / 日程 / 安防等壳层

差异集中在 **UART0 归属、bus 桥、Zigbee Host、map→控件、组网/房间产品规则**。

---

## 3. 本工程新增 / 改造的代码

### 3.1 仅存在于本工程的 Zigbee Host 模块

| 文件 | 作用 |
|------|------|
| `app_zigbee_ash.*` | ASH 成帧 / ACK / soft-resync |
| `app_zigbee_ezsp.*` | EZSP 编解码与常用命令 |
| `app_zigbee_gw.*` | 会话、建网、开窗、设备表、ZCL |
| `app_zigbee_gw_frame.*` / `app_zigbee_gw_proto.h` | 知易 `0xFE` 路径（模组若刷 FE 固件则自动探测） |
| `app_zigbee_map.*` / `app_zigbee_map_config.h` | short_addr/ep ↔ 房间控件；分类；`rebuild_model`；NVS |
| `app_zigbee_scene.*` | 情景包 + 传感器触发；后台 NVS |
| `app_zigbee_auto.*` | 遗留自动化（默认弱化，新逻辑走情景） |
| `hub_zb_ui.*` | 「Zigbee 组网」页 |

### 3.2 显著改造的共享文件

| 文件 | 相对中性的变化 |
|------|----------------|
| `main/main.c` | Zigbee 路径 claim UART0、启动 map/bridge/gw；RS485 自动 init 在 GW 下关闭 |
| `app_bus_bridge.*` | 从 Modbus 桥扩展为 Zigbee 控制/轮询/入网 API |
| `app_coexist.*` | 入网窗只暂停 Wi‑Fi **扫描**，禁止为 Zigbee 乱 `esp_wifi_stop` |
| `hub_model` / 房间页 | GW 下不预置 Demo；空房不画；ENV/CONTACT/MOTION 等产品规则 |
| `hub_pages_life` / `hub_device_ui` / `cloud_wifi` | 产品侧：Wi‑Fi 真关断、设置页功能开关、温湿度大字号等（见 §6） |
| `sdkconfig.defaults` | 默认打开 `ZIGBEE_GW`、关闭 RS485、打开 Zigbee map NVS |

### 3.3 协议栈形态（相对中性「无 Host」）

```text
UI (hub_zb_ui / hub_room_ui / scenes)
        │  禁止在 LVGL 回调里堵 UART
        ▼
app_bus_bridge  ──写队列 / permit / poll──►  app_zigbee_map (NVS)
        │                                         │
        ▼                                         ▼ rebuild_model
app_zigbee_gw  ◄── ASH/EZSP 或 0xFE ──►  ZYZBP008 NCP (UART0 @115200)
```

Host **自动探测**：复位后先走 ASH/EZSP；若模组为知易 FE 固件则切 `0xFE`。PC 知易工具连的是 **另一块 FE 棒上的网**，与本板 NCP 网 **不是同一张网**。

---

## 4. Zigbee 工作方式（详解）

本节说明「从硬件到屏幕控件」整条链路如何运转。产线入网步骤与排障表见 [ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md)。

### 4.1 角色分工：谁做什么

Zigbee 里本产品是一张 **独立协调器网络** 的中心，不是透传 USB 棒。

| 角色 | 本机对应 | 做什么 |
|------|----------|--------|
| **Host（主机）** | ESP32-S3 上的 `app_zigbee_gw` + bridge/map/UI | 决定开窗、记设备表、发 ZCL、映射房间控件 |
| **NCP（网络协处理器）** | 板上 ZYZBP008 模组 | 跑 EmberZNet 协议栈与 2.4 GHz RF；密钥等存在模组 token |
| **子设备** | 灯 / 开关 / 插座 / 门磁 / 人体 / 温湿度等 | 入网后听协调器；灯多为 **Router**，传感器多为 **End Device** |
| **Trust Center (TC)** | 本机协调器兼任 | 决定谁能加入；关窗后仍可允许 **已配对** unsecured rejoin |

物理连接：

```text
ESP32-S3 UART0 (GPIO43/44) ──GT4157 mux──► ZYZBP008
                     ▲
              GPIO_SW=Zigbee 侧；RF_PWREN / ZY_RST / ZY_PA00 由 expander 拉好
```

**重要认知**：PC「知易测试工具」连的是 **另一块 USB 棒** 上的协调器网。那张网上的灯 **不会** 自动出现在本板；必须对本板开窗并让子设备重新入网（或给模组刷知易 FE Host 固件走路线 B）。

### 4.2 两条 Host 协议（自动探测）

上电后 Host **先按 ASH/EZSP 对话**；若探测到知易 `0xFE` ACK，则整条路径切到 FE。

| 路线 | 模组固件 | 串口形态 | 何时出现 |
|------|----------|----------|----------|
| **A（默认）** | EmberZNet NCP（EZSP proto 13） | ASH 成帧 + EZSP 命令/回调 | 出厂模组常见形态 |
| **B** | 知易 Silicon Host | `0xFE …` 二进制帧 | 模组被刷成知易 Host 后自动接管 |

业务语义（开窗 → 入网上报 → 查端点/类型 → 控灯）两边对齐；**帧格式不同**，日志关键字也不同（A：`ZB-RX EZSP` / `trustCenterPostJoinHandler`；B：`FE` / `02 82` 等）。下文默认按 **路线 A** 描述。

分层对应关系：

```text
┌──────────────────────────────────────────────────────────┐
│  LVGL：hub_zb_ui（组网） / hub_room_ui（房间） / 情景页   │
│        ↑ 只投递，不直接读写 UART                          │
└───────────────────────────┬──────────────────────────────┘
                            │ app_bus_bridge_*（队列）
┌───────────────────────────▼──────────────────────────────┐
│  app_zigbee_map     绑定 short_addr ↔ 房间/槽位 → hub_model│
│  app_zigbee_scene   情景包 / 传感触发（后台 NVS）          │
└───────────────────────────┬──────────────────────────────┘
                            │
┌───────────────────────────▼──────────────────────────────┐
│  app_zigbee_gw      设备表、开窗状态机、ZCL 收发           │
│  app_zigbee_ash     ASH ACK / 重同步                      │
│  app_zigbee_ezsp    EZSP 编解码                           │
└───────────────────────────┬──────────────────────────────┘
                            │ UART0 @ 115200
┌───────────────────────────▼──────────────────────────────┐
│  ZYZBP008 NCP       Zigbee RF + 网络密钥 token            │
└──────────────────────────────────────────────────────────┘
```

### 4.3 上电启动顺序

`main` 在 `CONFIG_APP_ENABLE_ZIGBEE_GW=y` 时大致：

```text
1) board_uart0_claim_zigbee()     # mux→Zigbee，上电 RF，拉复位脚
2) app_zigbee_map_init()          # 读 NVS 绑定；重建前不假定设备在线
3) app_bus_bridge_start()         # 工作队列 + 启动 gw
4) app_zigbee_gw_start() / bringup
```

NCP bringup（ASH/EZSP）：

```text
ASH RST / RSTACK
  → EZSP version（proto 13）
  → setConfig（含 STACK_PROFILE=2 等，对齐 bellows）
  → setPolicy / addEndpoint(HA)
  → networkInit
       ├─ networkState==2（已入网）→ 沿用 NCP token 里的网，不 wipe
       └─ 未入网 → setInitialSecurityState → formNetwork（优选安静信道，常偏 ch25）
  → 加载主机设备表 NVS（zb_gw/devs）+ 从 map 补种
  → link OK → bus_bridge 可开始后台轮询（默认约 8s，见下）
```

健康日志关键字：`ASH RSTACK` → `EZSP version ok` → `NETWORK_UP` / `networkState=2` → `link OK ASH/EZSP`。

**已建网 + 主机表暂时为空 ≠ 可以 leave/reform。** 密钥在 NCP token；空表时只能等学习 / 从 map 补种，不能当「没网」重建。

### 4.4 开窗入网（用户按「打开网络」）

UI / API：`app_bus_bridge_permit_join(seconds)`（常见 60～120 s）。  
Host 侧对齐 Silicon / bellows `pre_permit`：

```text
app_coexist：暂停 Wi‑Fi **后台扫描**（不 esp_wifi_stop）
  → （必要时）ensure network；空表且未做 profile2 时一次性 reform
  → importTransientKey(EUI=00… 与 FF…, 密钥 ZigBeeAlliance09)
  → setPolicy(ALLOW_JOINS | ALLOW_UNSECURED_REJOINS) 
  → permitJoining(duration)          # EZSP 0x0022
  → ZDO Mgmt_Permit_Joining → 0xFFFC # 只广播开窗一次
  → stackStatus NETWORK_OPENED (0x9C)
  → 等待异步 CB：trustCenterPostJoinHandler (0x0024)   ← 真正「有设备进来」
  → Active_EP → Simple_Desc → 分类 → 写入主机设备表 → 刷新组网页
关窗（到期或手动，**一次性** s_join_close_done）：
  → permitJoining(0) + clearTransientKey
  → setPolicy(ALLOW_UNSECURED_REJOINS)  # 拒全新入网，允许已配对 rejoin
  → **禁止**循环再发 Mgmt_Permit_Joining(0)（会空口风暴，拖死 ZCL）
```

入网成功后主机还会：

1. 查端点 / 简单描述，按 HA `device_id` + 簇优先级分类（灯 / 彩灯 / 插座 / 门磁 / 人体 / 温湿度…）。
2. 传感设备：在约 60 s 内 Bind → Configure Reporting → 写 IAS CIE（重入网会再做）。
3. 组网页出现设备卡；用户选房间 → `app_bus_bridge_bind_device` → `app_zigbee_map` 持久化 → `rebuild_model` 生成房间控件。

开窗期内：

- **跳过**常规 OnOff/Level 状态轮询，避免和入网 CB 抢 UART。  
- 假 `NETWORK_CLOSED` 且窗口未到期 → **按剩余时间 re-permit**，不要当真正关网。  
- ASH 超时：先 nudge；连续失败才 soft-resync；resync 后必须重配 config/endpoint 再 `networkInit`，并视情况 re-permit。

### 4.5 从「入网」到「房间能控」

```text
子设备 0x0024 入网
    → 主机设备表（RAM + NVS zb_gw/devs）
    → 组网页列表（可改类型芯片）
    → 用户分配房间
    → app_zigbee_map（short_addr / ep / room / slot，NVS）
    → app_zigbee_map_rebuild_model()
    → hub_model 生成控件（空房不显示）
    → hub_room_ui 绘制；点击 → app_bus_bridge_notify_widget()
```

**设备模型**：一行一台物理设备（按 MAC / short_addr），`endpoint=0` 表示整机；多路开关在同一卡片上用 L1/L2… 芯片，下发时再扇出到各 EP。

### 4.6 控制与状态：怎么下发、怎么回读

**下发（用户点控件 / 情景 / 房间全开全关）**

```text
LVGL 回调
  → app_bus_bridge_notify_widget(room, slot)   # 只入队，立即返回
  → worker：按 map 解析 short_addr / ep
  → app_zigbee_gw_ctrl_onoff / level / color_* 
  → EZSP sendUnicast → NCP → 空口 ZCL
```

| 控件意图 | ZCL |
|----------|-----|
| 开关 | Cluster `0x0006` On/Off |
| 调光 / 亮度 | `0x0008` Move to Level |
| 彩灯 RGB / 色温 | `0x0300` Color Control（+ Level） |

队列策略（产品侧已优化）：同 `(addr,ep,cmd)` 合并为最新值；TX 间隔约 100～160 ms；多 EP 扇出约 70 ms；控制突发期 / 情景 `hold_air` 期间跳过轮询，避免读超时挤占空口。

**回读 / 状态**

| 类型 | 方式 |
|------|------|
| 灯 / 插座等市电可控设备 | `bus_bridge` 周期 ZCL Read（默认约 8 s）；入网窗与控制突发期跳过；连续失败 → backoff |
| 门磁 / 人体 / 温湿度 | **只收上报**（Report / IAS ZoneStatus）；不轮询 OnOff |
| 温湿度数值 | Temp `0x0402`、RH `0x0405` → 控件 `level=°C`、`hue=RH%`，并可馈入首页气候条 |

### 4.7 传感器与情景自动化

传感器不参与「开关控件」语义：`APP_ZB_ENC_SENSOR`，UI 为 `HUB_W_CONTACT` / `HUB_W_MOTION` / `HUB_W_ENV`。

上报进入 `app_zigbee_gw` 解析后：

1. 更新 `hub_model` 对应控件状态（开/关、有人/无人、温湿度）。
2. `app_zigbee_scene` 按情景包评估触发（门磁开/关、有人/无人、温度/湿度阈值）。
3. 命中且开启「自动」→ `scene_run`：先 `hold_air`，再把勾选的执行目标入队下发。

防抖：同包约 2 s debounce；已激活则跳过；**不用**全局 cooldown（否则「关门离家」会被「开门回家」误压制）。

### 4.8 重启后为什么还能控（持久化）

| 数据 | 存放 | 作用 |
|------|------|------|
| 网络密钥 / 协调器网参数 | NCP **token**（模组内） | 重启后 `networkInit` 恢复同一张网 |
| 主机设备表（NWK、MAC、类型、EP…） | ESP NVS `zb_gw/devs` | Host 记得「有哪些子设备」 |
| 房间绑定 map | ESP NVS（`CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS`） | 记得分到哪一房哪一槽 |
| 情景包 | ESP NVS（后台任务写） | 情景与触发配置 |

上电后：先恢复 map/设备表（seed 时 **online=0**），再靠空口流量或主动探测把在线状态拉起来。关窗策略保留 `ALLOW_UNSECURED_REJOINS`，已配对设备断电再上电可 rejoin，**不必**每次出厂复位。

只有换网 / 主动 leave+reform / 清空相关 NVS 才需要子设备重新配对。

### 4.9 与 Wi‑Fi / LVGL 的共存规则

| 场景 | 做法 | 原因 |
|------|------|------|
| 入网开窗 | 只停 Wi‑Fi **扫描** | 2.4 GHz 扫描干扰入网；`esp_wifi_stop` 易抖坏 ASH |
| Zigbee 信道 | form 时选安静信道，产品侧常偏 **ch25** | 避开常见 Wi‑Fi 占用 |
| UI 点击 | 只调 `app_bus_bridge_*` | LVGL 线程禁止阻塞 UART |
| 看门狗 | LVGL 任务未订阅 TWDT 时勿 `esp_task_wdt_reset` | 否则刷 `task not found` |

### 4.10 日志怎么读（最短路径）

| 日志 | 含义 |
|------|------|
| `ZB-TX` / `ZB-RX` | Host↔NCP 方向；有 `ZB-RX EZSP RSP` 说明 UART 收发正常 |
| `NETWORK_OPENED` | 开窗成功 |
| `ZB-RX join` / `trustCenterPostJoinHandler` | 子设备真正入网 |
| `device ready` | 类型查清，可控制或可显示传感 |
| `childCount=0` | **正常**（多数灯是 Router，不在 child 表） |
| `networkState=2` | 协调器仍在网；resync 后若变成 0 必须 `networkInit` 拉回 |
| `GT911` / I2C 超时 | 触摸总线，**不是** Zigbee 失败 |

更完整的「症状 → 根因 → 对策」见 [ZIGBEE_GUIDE.md §6](./ZIGBEE_GUIDE.md)。

### 4.11 二次开发时改哪一层

| 你想做的事 | 主要改动点 |
|------------|------------|
| 新灯具类型 / 新传感器 | `app_zigbee_classify` + gw 报告解析 + `hub_room_ui` 绘制 |
| 新控制命令 | `app_bus_bridge` / `app_zigbee_gw_ctrl_*`（仍走队列） |
| 改入网策略 | `app_zigbee_gw` permit / TC policy（严守关窗 one-shot） |
| 改房间呈现 | `hub_zb_ui` / `hub_room_ui` / map `rebuild_model` |
| 改自动化 | `app_zigbee_scene`（勿在 LVGL 路径 `nvs_commit`） |

---

## 5. 产品行为规则（中性没有或较弱）

1. **无演示设备**：上电房间为空，直到子设备入网并绑定。
2. **空房间隐藏**：Tab / 首页格只显示有绑定设备的房间。
3. **设备模型**：一机一卡（`endpoint=0`），多路用 gang 芯片；彩灯 `HUB_W_RGB`。
4. **传感器只读**：门磁 / 人体 / 温湿度走上报，不轮询 OnOff。
5. **入网关窗**：开窗一次；关窗 **one-shot**（禁止循环 `Mgmt_Permit_Joining(0)`）。
6. **持久化**：主机设备表 + 绑定 map NVS；重启后已配对设备仍可控（对齐市面网关预期）。
7. **共存**：入网期只停 Wi‑Fi 后台扫描，不停整机 Wi‑Fi radio。
8. **情景编辑**：编辑只改 RAM；离开后再后台写 NVS，避免 Flash 卡顿撕裂 UI。

实现红线摘要见根目录 [AGENTS.md](../AGENTS.md)。

---

## 6. 近期相对基线的产品优化（本分叉上的演进）

下列改动发生在 `_zb_gw` 产品路径上，中性树 **不要求** 同步：

| 主题 | 改动要点 |
|------|----------|
| UI 看门狗误报 | 去掉 LVGL 任务上误用的 `esp_task_wdt_reset`（未订阅会刷 `task not found`） |
| 温湿度显示 | 首页 / 待机 / 房间 `HUB_W_ENV`：数值 `hub_font_clock`，单位 `hub_font`；ENV 行用 `SIZE_CONTENT` 防重叠 |
| Wi‑Fi 开关 | `wifi_management_stop_user()` 真正 `esp_wifi_stop` + NVS `wifi_cfg/en`；启动尊重用户关闭 |
| 设置页功能开关 | 按编译项显示：Wi‑Fi / MQTT(HA) /（可选）RS485；Zigbee 只显示状态 |
| 幽灵设备 / prune | map seed 不标 online；刷新可探测已绑定离线市电节点 |
| 情景 / 房间布局 | 编辑防撕裂；房间控件按 HALF/FULL 预算分页 |
| 交付物 | `release/yc_s3_02_zb_gw_full_16MB.bin` 整片合并固件（bootloader+表+app+SPIFFS） |

---

## 7. 配置与构建

### 7.1 关键默认（`sdkconfig.defaults`）

```text
CONFIG_APP_ENABLE_ZIGBEE_GW=y
# CONFIG_APP_ENABLE_RS485 is not set
CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS=y
CONFIG_ESP_CONSOLE_USB_SERIAL_JTAG=y   # 释放 UART0
```

本产品当前常见配套：`CONFIG_APP_FEATURE_HA_MQTT=y`（巴法 MQTT 默认关）。  
RS485 在本默认下 **不编译进产品路径**；若强行打开会与 Zigbee 争用 UART0。

### 7.2 构建与整包

```powershell
cd e:\show\lvglframe\customer_sdk_yc_s3_02_zb_gw
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

整包镜像（已合并各分区，从 `0x0` 刷）：

```text
release/yc_s3_02_zb_gw_full_16MB.bin
```

默认 UI 主题：`APP_UI_THEME_SLATE`（`main/app_ui_theme_select.h`）。

---

## 8. 文档地图（本工程该读什么）

| 文档 | 用途 |
|------|------|
| **本文** `PRODUCT_ZB_GW_OVERVIEW.md` | 与中性差异、改动总览、**§4 Zigbee 工作方式**、合回边界 |
| [ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md) | 入网 SOP、设备分类、稳定性红线 |
| [ANALYSIS_OPTIMIZATION.md](./ANALYSIS_OPTIMIZATION.md) | 为什么分叉、协议/共存实验记录 |
| [DEV_API.md](./DEV_API.md) | 二次开发 API |
| [AGENTS.md](../AGENTS.md) | 给 Agent / 维护者的硬规则 |
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 引脚与 mux |
| 中性树 README / DEV_API | 仅作「共享底板」对照，勿当本产品默认 |

---

## 9. 维护原则（避免再次搅混）

1. **中性 SDK** 继续服务「RS485 / Modbus / 短时 Zigbee probe」客户。
2. **本工程** 只演进网关产品：Host 稳定性、map/UI、情景、共存、交付镜像。
3. 板级 bugfix（CH390 / ALS / 触摸）可两边各自 cherry-pick，但 **不要** 把 `ZIGBEE_GW=y`、关 RS485、空房规则、Host 栈默认合回中性。
4. 改 UART / 入网 / 轮询前必读 `AGENTS.md` 与 `ZIGBEE_GUIDE.md` 红线。

---

## 10. 修订记录

| 日期 | 说明 |
|------|------|
| 2026-11-20 | 初版：梳理分叉定位、与中性差异、模块清单、产品规则与近期优化 |
| 2026-11-20 | 增补 §4 Zigbee 工作方式：角色、协议、上电、入网、控制、传感、持久化、共存与日志 |
