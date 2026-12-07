# YC-S3-02 Zigbee 网关功能文档

面向产品联调、二次开发与排障。配套阅读：

- [PRODUCT_ZB_GW_OVERVIEW.md](./PRODUCT_ZB_GW_OVERVIEW.md) §4 — Zigbee **工作方式**总述（角色 / 上电 / 入网 / 控制 / 持久化）
- [ANALYSIS_OPTIMIZATION.md](./ANALYSIS_OPTIMIZATION.md) — 演进与实验记录
- [DEV_API.md](./DEV_API.md) — API 表
- [AGENTS.md](../AGENTS.md) — 实现红线

---

## 1. 功能概览

本工程是「屏中控 + Zigbee 协调器」产品路径：ESP32-S3 做 Host，板上 ZYZBP008 模组做 NCP，灯具/开关经空口入网后映射到 LVGL 房间控件。

| 能力 | 说明 |
|------|------|
| 建网 / 开窗入网 | EmberZNet ASH/EZSP；开窗 60～120s，等 `trustCenterPostJoinHandler(0x0024)` |
| 设备发现 | Active_EP → Simple_Desc → 分类（灯/调光/彩灯/插座/开关/门窗/人体/温湿度…） |
| 控制 / 传感 | 灯控 ZCL OnOff/Level/Color；传感器只读上报（IAS / Temp / RH / Occupancy） |
| 房间 UI | 仅显示已绑定设备；控件随 tile 尺寸自适应 |
| 持久化 | 绑定 map + 主机设备表 NVS；NCP token 存网络密钥 |
| 协议自适应 | 默认 ASH/EZSP；若模组刷知易 Host 固件则自动走 `0xFE` |

**市面网关常态**：重启后已配对设备仍可控，无需每次出厂复位。本机也按此目标实现（主机表 NVS + 关窗允许 unsecured rejoin）。只有换网 / leave+reform / 清 NVS 才需要重新配对。

---

## 2. 系统架构

```text
┌─────────────┐   notify/permit/bind    ┌──────────────────┐
│ hub_zb_ui / │ ───────────────────────► │ app_bus_bridge   │  ← 禁止在 LVGL 回调里堵 UART
│ hub_room_ui │ ◄── rebuild_model ────── │ app_zigbee_map   │
└─────────────┘                         └────────┬─────────┘
                                                 │
                                        ┌────────▼─────────┐
                                        │ app_zigbee_gw    │  UART0 @115200
                                        │ ash / ezsp / FE  │
                                        └────────┬─────────┘
                                                 │
                                        ┌────────▼─────────┐
                                        │ ZYZBP008 NCP     │  Zigbee RF
                                        └──────────────────┘
```

| 层 | 文件 | 职责 |
|----|------|------|
| UI | `hub_zb_ui.c` / `hub_room_ui.c` | 组网页、房间控件 |
| 桥 | `app_bus_bridge.c` | 写队列、permit、轮询（入网窗内跳过） |
| 点表 | `app_zigbee_map.*` | 房间绑定、分类、`rebuild_model`、NVS |
| 驱动 | `app_zigbee_gw.c` | ASH/EZSP 会话、设备表、ZCL、入网窗 |
| 帧 | `app_zigbee_ash.*` / `app_zigbee_ezsp.h` / `app_zigbee_gw_frame.*` | 编解码 |
| 板级 | `board_uart_mux` / `board_io_expander` / `app_coexist` | UART0 独占、电源脚、Wi-Fi 扫描暂停 |

---

## 3. 如何启用 / 加入 Zigbee 功能

### 3.1 本工程（产品默认已开）

1. `menuconfig` / `sdkconfig`：
   - `CONFIG_APP_ENABLE_ZIGBEE_GW=y`
   - UART0 **不要**当 console；RS485 产品路径关闭（与 Zigbee 互斥）
2. 上电：`main` → `app_zigbee_map_init` → `app_bus_bridge_start` → `app_zigbee_gw_start`
3. 日志应出现：`ASH RSTACK` → `EZSP version ok` → `NETWORK_UP` → `link OK ASH/EZSP`
4. UI：组网页「打开网络」→ `app_bus_bridge_permit_join` → 开窗

### 3.2 从中性 SDK 迁到本产品路径时注意

| 项 | 中性 SDK | 本工程 `_zb_gw` |
|----|----------|----------------|
| UART0 | RS485 / 短时 probe | 永久 Zigbee |
| hub_model | 可有 Demo 控件 | 空，仅 map 绑定生成 |
| 默认工程 | 勿把 Zigbee 默认合回中性树 | 独立 fork |

硬件：`GPIO_SW=1`（UART→Zigbee）、`RF_PWREN=1`、`ZY_RST=1`、`ZY_PA00=1`；天线接好。引脚见 [BOARD_PINOUT.md](./BOARD_PINOUT.md)。

### 3.3 已支持的 HA device_id → 控件

| device_id | 控件 | 说明 |
|-----------|------|------|
| `0x0100` | 开关灯 | On/Off Light |
| `0x0101` / `0x010C` | 调光 | Dimmable / tunable white |
| `0x0102` | 彩灯 | Color dimmable |
| `0x0009` / `0x000A` / `0x010A` | 插座 | Outlet |
| `0x0000` / `0x0103` | 开关 | On/Off switch |
| `0x0400` / `0x000D` | 门窗 | IAS Zone / simple sensor（默认门磁） |
| `0x0107` | 人体存在 | Occupancy / 毫米波存在 |
| `0x0302` / `0x0402` / `0x0303` | 温湿度 | Temp / humidity |
| `0x0051` | 插座 | On/Off plug-in unit |
| `0x010D` | 彩灯 | Extended color light |

组网页可手动改类型（自动 / 灯 / 调光 / 彩灯 / 插座 / 门窗 / 人体存在 / 温湿度）。

**簇优先**：Simple_Desc 含 `0x0402/0405/0406/0500` 时按传感器分类（国产设备常报错 device_id）。

| 传感形态 | 判定 | UI |
|----------|------|-----|
| Occupancy `0x0406` | 毫米波/占用存在 | 人体存在 · 有人/无人 |
| Occupancy + IAS | PIR+24GHz 双鉴 | 双鉴存在 |
| IAS ZoneType `0x000D` | PIR 移动 | 人体存在（Enroll 后纠正） |
| IAS ZoneType `0x0015` | 门窗 | 门窗 |

传感器为**只读**：不发 OnOff；状态来自 ZCL Report / IAS ZoneStatus（Alarm1\|Alarm2）。温湿度：`level=°C`，`hue=RH%`。

**入网后自动配置（知易手册）**：发现传感簇后主机在约 60s 内执行 Bind（Temp/RH/Occupancy/Power/IAS）→ Configure Reporting → 写 IAS CIE。传感器重入网会再次 Bind/CIE。开窗期间勿控灯。

**房间组网**：`CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS=y` 持久化房间绑定；断电后 NCP token + 主机 map/设备表恢复，子设备 unsecured rejoin 后 `resolve_nwk` 继续控。房间页「房间全开/全关」与情景页会批量下发该房/全屋可控设备。

### 3.6 情景 + 自动化

| 能力 | 说明 |
|------|------|
| 情景列表 | 可滚动卡片；**执行**立即下发；**点卡片**进入单情景配置 |
| 情景包 | `app_zigbee_scene`（NVS）：每情景独立勾选关联灯/开关 + 门磁/人体/温湿度触发源 |
| 自动化 | 情景详情里开「自动」并选触发：门磁开/关、有人/无人、温度>/&lt;、湿度>/&lt;（可设阈值） |
| 执行 | 只推送已勾选的执行目标；未勾选设备时回退旧版 `hub_model_apply_scene` 全房逻辑 |
| 首页温湿度 | Zigbee `HUB_W_ENV` 上报 / 每 30s Read Attr → `hub_climate_note_zigbee_*` → 首页；并评估温度/湿度情景触发 |

默认：`回家` 自动·门磁开；其它情景默认手动。勾选具体门磁后仅该传感器可触发；不勾选传感源则同类型任意传感器可触发。

**门磁开与关**：一个情景只有一种触发。开门开灯 / 关门关灯请分别配置两个情景（如回家=门磁开，离家=门磁关），并都打开「自动」，且**勾选灯为目标**（仅勾选门磁不会控灯）。

**单设备细化**：情景详情里可设亮度、RGB 色温预设（暗棕/暖白/…）、多路端点（全部或 EP1/2/…）。

### 3.4 二次开发：再加一种新设备控件

1. 入网后看日志 `device ready … profile=… device=0x….`
2. 在 `hub_model.h` 增加 `HUB_W_*`（若需要）+ `hub_model.c` 中英文标签
3. `app_zigbee_classify` 映射 device_id；`app_zigbee_gw` 解析对应 ZCL 簇并 `emit_report`
4. `hub_room_ui` `paint_widget` + `hub_zb_ui` 分配芯片
5. 可控设备：`app_bus_bridge_notify_widget` → `ctrl_*`；传感器：`poll=false` + report 路径
6. 多路设备：一行一 MAC，`endpoint=0` 扇出

### 3.5 两条固件路线（勿混淆）

| 路线 | 模组固件 | Host | 说明 |
|------|----------|------|------|
| **A（默认）** | EmberZNet NCP | 本板 ASH/EZSP | 与 PC 知易工具**不是同一张网** |
| **B** | 知易 Silicon Host (`0xFE`) | 本板 FE 路径自动探测 | 与 PC/GTK 工具同协议 |

PC「知易测试工具」控的是 **USB 棒那张网**；棒上已入网的灯不会自动出现在本板。要对齐工具行为：刷知易 Host 固件；或关棒后灯具出厂复位，对本板开窗。

---

## 4. 标准入网操作（给测试 / 产线）

```text
1. 确认日志：link OK、pan/ch 正常（常见 ch=25）
2. 关掉知易 USB 棒 / 其它协调器（否则灯会进别人的网）
3. UI「打开网络」→ 先 prune 剔除未绑定且无应答的市电幽灵设备 → NETWORK_OPENED
4. 120s 内：灯具/开关/传感器 出厂复位 → 贴面板 <1m（开窗时勿控灯）
5. 成功：ZB-RX join trustCenterPostJoinHandler(0x0024)
6. 自动查端点/类型（传感器 Bind/CIE）→ 组网页出现设备卡 → 分配房间
7. 房间页可开关/调光；重启后应仍在（NVS + NCP token）
```

开窗前/刷新：去掉「未绑房间 + 探测无应答」的灯/插座行；睡眠传感器保留。NVS 恢复先 `online=0`，有应答后再在线。

**成功日志关键字**

| 关键字 | 含义 |
|--------|------|
| `NETWORK_OPENED` | 开窗成功 |
| `ZB-RX join trustCenterPostJoinHandler` | 子设备入网（主路径） |
| `device ready … ctrl_onoff` | 类型就绪可控制 |
| `device table NVS save/restore` | 主机表持久化 |
| `Step1 ASH ok networkState=2` | 开窗期链路仍健康 |

**不要误判**

| 现象 | 说明 |
|------|------|
| `childCount=0` | 多数灯是 Router，不进 child 表，正常 |
| `GT911` / I2C 超时 | 与 Zigbee UART 无关 |
| `join denied decision=2` | 关窗后拒新入网，正常；已配对应走 rejoin |
| 工具里能控、本板没有 | 两张不同的网，见 §3.4 |

---

## 5. 入网与控制时序（EZSP）

### 5.1 上电

```text
mux→Zigbee + RF 上电 + nRST
  → ASH RST / RSTACK
  → EZSP version (proto 13)
  → bellows setConfig（含 STACK_PROFILE=2）
  → setPolicy / addEndpoint(HA)
  → networkInit → networkState==2？沿用 token 网 : formNetwork
  → 加载 NVS 设备表 + map 补种
```

### 5.2 开窗（对齐 bellows `pre_permit`）

```text
暂停 Wi-Fi 后台扫描（不停 radio）
  → importTransientKey(00… + FF…, ZigBeeAlliance09)
  → setPolicy(ALLOW_JOINS | ALLOW_UNSECURED_REJOINS)
  → permitJoining(dur) + ZDO Mgmt_Permit_Joining → 0xFFFC
  → NETWORK_OPENED → 等 0x0024
  → Active_EP / Simple_Desc → UI
关窗（一次性）：
  → permitJoining(0) + clearTransient
  → setPolicy(ALLOW_UNSECURED_REJOINS)   // 允许已配对 rejoin，拒全新入网
  → 禁止循环广播 Mgmt_Permit_Joining(0)
```

### 5.3 控制

| 动作 | API / 簇 |
|------|----------|
| 开关 | `app_zigbee_gw_ctrl_onoff` → ZCL 0x0006 |
| 调光 | `ctrl_level` → ZCL 0x0008 Move-to-Level |
| 彩灯 | `HUB_W_RGB` → Level + Color 0x0300 |
| 读状态 | 轮询 5s；**开窗期内跳过** |

---

## 6. 问题清单与对策（联调踩坑）

按「症状 → 根因 → 做法」整理，便于对照串口日志。

### 6.1 环境 / 产品认知

| # | 症状 | 根因 | 方法 |
|---|------|------|------|
| 1 | 工具能控，本板没有设备 | 工具=USB 棒 FE 网；本板=另一张 NCP 网 | 关棒 → 灯出厂复位 → 对本板开窗；或刷知易 Host |
| 2 | 开窗无 `0x0024` | 灯未复位 / 贴太远 / 仍挂旧网 | 真出厂复位，&lt;1m，关其它协调器 |
| 3 | 同信道有 `allowJoin=1` 外网 | 知易棒仍开着抢灯 | 关棒；空表时可 migrate 信道 |

### 6.2 UART / ASH 链路

| # | 症状 | 根因 | 方法 |
|---|------|------|------|
| 4 | 只有 `ZB-TX` 无 `ZB-RX` | mux/电源/波特率/接线 | 查 `GPIO_SW/RF_PWREN/RST/PA00`；确认 115200 |
| 5 | 开窗后整窗 `EZSP timeout` | 过期 ASH ACK 把 `frm_tx` 回退 → 帧号重复 | **禁止**盲目 `frm_tx=ack_num`；忽略 stale ACK |
| 6 | soft-resync 后 `networkInit=0x93` | RST 后未重配 config/endpoint | resync：config + addEndpoint → networkInit |
| 7 | 开窗期 soft-resync 丢掉入网 CB | 窗内乱 RST | 先 nudge；连续失败再恢复并 **re-permit** |
| 8 | 上电 `ASH NAK` / 中途 FE 探测 | start 与 UI「打开串口」竞态 | `s_bringup_busy` 串行；已见 ASH 禁止 FE probe |

### 6.3 入网窗 / TC 策略

| # | 症状 | 根因 | 方法 |
|---|------|------|------|
| 9 | 开窗几秒就 `NETWORK_CLOSED` | 假 CLOSED / 关窗风暴 | 窗未到期则 re-permit；关窗 **一次性** |
| 10 | 关窗后 ZCL 全超时 | 循环 `Mgmt_Permit_Joining(0)` 空口风暴 | 本地 `permit(0)`，不广播关窗 |
| 11 | 已配对灯断电后要再出厂复位 | 主机表仅 RAM；TC=0 拒 rejoin；空表误 reform | NVS `zb_gw/devs`；关窗 `ALLOW_UNSECURED_REJOINS`；已建网不因空表 leave |
| 12 | `decision=2` 仍 MAC merge | 把 DENY 临时 NWK 写进表 | DENY/NO_ACTION **禁止** merge |

### 6.4 RF / 共存

| # | 症状 | 根因 | 方法 |
|---|------|------|------|
| 13 | 入网极不稳定 | Wi-Fi 扫描占 2.4G | 开窗暂停后台扫描；优先 ch25 |
| 14 | `esp_wifi_stop` 后 ASH 易挂 | 开窗中途 radio stop/start 抖动 | **只停扫描**，不停 STA radio |
| 15 | energy_hits=0 且棒在旁狂发 | 天线/RF 通路 | 查 IPEX、RF_PWREN、焊接 |

### 6.5 UI / 模型

| # | 症状 | 根因 | 方法 |
|---|------|------|------|
| 16 | 入网了房间没有控件 | 未绑定 map / rebuild | 组网页分配房间；`map_rebuild_model` |
| 17 | 多路灯变成多张卡 | 按 EP 建行 | 一 MAC 一行，`ep=0` 扇出 |
| 18 | LVGL 卡顿 / 看门狗 | 回调里同步 Zigbee UART | 一律 `app_bus_bridge_*` 队列 |

---

## 7. 稳定性红线（改代码必守）

1. **LVGL 线程禁止阻塞 Zigbee UART**（用 bridge 队列）。
2. **关窗一次性**（`s_join_close_done`）；禁止循环 ZDO dur=0。
3. **ASH**：勿用过期 ACK 回退 `frm_tx`；soft-resync 必须 config+endpoint+`networkInit`。
4. **开窗期**：假 `NETWORK_CLOSED` → re-permit；链路死透才 RST 并恢复网络。
5. **已建网**：主机表空 ≠ 可以 leave/reform。
6. **DENY join**：不写设备表、不做 MAC merge。
7. **共存**：入网暂停 Wi-Fi 扫描，不 `esp_wifi_stop`。
8. **勿把本工程 Zigbee 默认合回中性 SDK**。

---

## 8. 验证清单

- [ ] 上电：`ASH RSTACK` + `EZSP version` + `NETWORK_UP` + `link OK`
- [ ] 开窗：`NETWORK_OPENED`；保活可见 `ASH ok networkState=2`（不应整窗 timeout）
- [ ] 关棒 + 灯复位贴面板 → `ZB-RX join` → `device ready`
- [ ] 分配房间 → 房间页开关/调光有效
- [ ] 重启：设备仍在（NVS restore / 空口学习）；无需再出厂复位即可控制
- [ ] 关窗后新灯不能入；已配对断电上电可 rejoin
- [ ] 开窗期内 UI 刷新/轮询不刷爆 UART

---

## 9. 关键 API 速查

| API | 用途 |
|-----|------|
| `app_zigbee_gw_start` / `open_uart` | 拉起 / 诊断链路 |
| `app_bus_bridge_permit_join` | UI 开窗 |
| `app_bus_bridge_discover` / `bind_device` | 刷新 / 分类并分房 |
| `app_bus_bridge_notify_widget` | 控件变更下发 |
| `app_zigbee_gw_ctrl_onoff/level/color_*` | ZCL 控制（`ep=0` 扇出） |
| `app_zigbee_map_rebuild_model` | 绑定 → 房间控件 |
| `app_zigbee_gw_log_devices` | 打印主机设备表 |

头文件：`app_zigbee_gw.h` · `app_zigbee_map.h` · `app_bus_bridge.h` · `app_coexist.h`。

---

## 10. 文档与代码索引

| 文档 | 内容 |
|------|------|
| [PRODUCT_ZB_GW_OVERVIEW.md](./PRODUCT_ZB_GW_OVERVIEW.md) §4 | Zigbee 工作方式总述 |
| 本文 | 功能、启用、入网 SOP、踩坑与红线 |
| [ANALYSIS_OPTIMIZATION.md](./ANALYSIS_OPTIMIZATION.md) | 详细演进与实验记录 |
| [DEV_API.md](./DEV_API.md) | API 全集 |
| [BOARD_PINOUT.md](./BOARD_PINOUT.md) | 硬件脚 |
| [AGENTS.md](../AGENTS.md) | Agent / 实现约束 |

Silicon 公开参考：

- [Trust Center Frames — 0x0024](https://docs.silabs.com/zigbee/latest/sisdk-ezsp-reference-guide/10-trust-center-frames)
- [Network Management — permitJoining 0x0022](https://docs.silabs.com/zigbee/latest/sisdk-ezsp-reference-guide/4-network-management-frames)
- 参考主机：[bellows](https://github.com/zigpy/bellows) `pre_permit`
