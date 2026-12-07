# YC-S3-02 Zigbee Gateway — 分析与优化

本工程从中性 SDK `customer_sdk_yc_s3_02` **复制后独立演进**，专做「屏中控 + Zigbee 网关」产品路径。  
中性树继续保留 RS485/Modbus 与短时 Zigbee probe，互不污染。

**产品总览 / 与中性差异**：[PRODUCT_ZB_GW_OVERVIEW.md](./PRODUCT_ZB_GW_OVERVIEW.md)。  
**产品联调请先读**：[ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md)（功能、入网 SOP、踩坑表、稳定性红线）。本文偏演进与实验记录。

---

## 1. 为什么单独开工程

| 点 | 说明 |
|----|------|
| UART0 互斥 | GT4157 上 RS485 与 Zigbee 不能同时开 |
| 点表语义 | Zigbee = short_addr/ep；与 Modbus 分离 |
| 回归面 | Hub UI / 主题 / ETH·ALS 可共享；传输层分叉 |

---

## 2. 目标架构

```mermaid
flowchart TB
  UI[LVGL Hub]
  ZbUI[hub_zb_ui]
  Bridge[app_bus_bridge]
  Map[app_zigbee_map]
  Gw[app_zigbee_gw]
  Frame[app_zigbee_gw_frame]
  Mod[ZYZBP008]

  UI --> ZbUI
  ZbUI -->|permit discover bind| Bridge
  UI -->|notify_widget| Bridge
  Bridge --> Map
  Bridge --> Gw
  Gw --> Frame
  Frame -->|UART0 0xFE| Mod
  Map -->|rebuild_model| UI
```

Host 协议（自动探测）：
- 本板模组：**EmberZNet NCP 7.4.5** / EZSP proto **13**（ASH + EZSP v8+ 扩展帧）
- 若收到知易 `0xFE` ACK → 知易 Host 协议 v1.11（另一固件）  
PC「知易测试工具」的 FE 日志**不能**直接用于本板 NCP。

### ASH/EZSP 当前上电流程

```text
UART0 mux + RF_PWREN + PA00=1 + RST
  → ASH RST / RSTACK
  → EZSP version (proto 13)
  → setConfig(securityLevel=5) + setPolicy(TC allow joins)
  → addEndpoint(HA)
  → networkInit          # 0x93 NOT_JOINED = 可建网；已入网则直接用
  → networkState         # 2=joined → 跳过 form
  → setInitialSecurityState (hashed TCLK + random NWK key)
  → formNetwork (20B params, pan≠0xFFFF, ch 15)
  → stackStatus NETWORK_UP (0x90)  + form status 0x00
  → link OK / bus_bridge poll
UI「打开网络」(Silicon 公开 EZSP Step-1，对齐 bellows `pre_permit`)：
  → 暂停 Wi-Fi **后台扫描**（不停 radio）
  → ensure_network；空表且未做 prof2 时一次性 STACK_PROFILE=2 reform（已建网不因空表 wipe）
  → importTransientKey(EUI=00… + FF…, ZigBeeAlliance09)        # EZSP 0x0111
  → setPolicy(TC, ALLOW_JOINS|ALLOW_UNSECURED_REJOINS)         # 0x0055
  → permitJoining(duration)                                    # 0x0022
  → ZDO Mgmt_Permit_Joining → 0xFFFC（仅开窗广播一次）
  → stackStatus NETWORK_OPENED (0x9C)
  → **等待** trustCenterPostJoinHandler (0x0024)
  → ZDO Active_EP → Simple_Desc → UI；主机表 NVS 保存
  → 关窗一次性：permit(0)+clearTransient+ALLOW_UNSECURED_REJOINS（禁止循环 ZDO dur=0）
```

**物理口**：Zigbee NCP = **UART0**（ASH @115200）。板上 **I2C** 只服务 GT911 触摸/扩展芯片，与 Zigbee 无关；日志里的 `GT911`/`I2C` 超时不要当成组网失败。

公开文档入口：
- [Trust Center Frames](https://docs.silabs.com/zigbee/latest/sisdk-ezsp-reference-guide/10-trust-center-frames) — `trustCenterPostJoinHandler` 0x0024
- [Network Management Frames](https://docs.silabs.com/zigbee/latest/sisdk-ezsp-reference-guide/4-network-management-frames) — `permitJoining` 0x0022
- 参考主机实现：[bellows `pre_permit`](https://github.com/zigpy/bellows)（`importTransientKey` + TC policy）

日志标记：`ZB-TX` = Host→NCP，`ZB-RX` = NCP→Host（含 ASH 原始帧与 EZSP RSP/CB）。  
有 `ZB-RX EZSP RSP` 即 UART 收发正常；`device table: 0` 表示开窗期内**无子设备入网**，不是“只有 TX”。

EZSP 帧 ID（UG100 / bellows / Silicon sisdk-ezsp，易混）：
| ID | 命令 | 说明 |
|----|------|------|
| `0x0029` | `getParentChildParameters` | 回 `childCount`+parent（固定 ~11B） |
| `0x004A` | `getChildData` | 按 index 取子节点；**路由器不在 child 表** |
| `0x0024` | `trustCenterPostJoinHandler` | Silicon 公开名（旧称 trustCenterJoinHandler）；入网主路径 NWK+MAC |
| `0x0022` | `permitJoining` | 开窗；需窗口内复位子设备 |
| `0x0111` | `importTransientKey` | ZB3 瞬时 TCLK（FF… + ZigBeeAlliance09） |
| `0x0028` | `getNetworkParameters` | **status + nodeType + params**（漏读 nodeType 会把 txPower 当成 channel） |

看不到子设备的常见原因：
1. 开窗内未复位/配对子设备 → 无 `ZB-RX join`
2. 多数灯是 **Router**，不会进 child 表（`childCount=0` 正常）
3. RF 信道须在 11..26；与 WiFi 同频段时优先 ch25
4. UART 有 `ZB-RX EZSP RSP` 时不是“只发不收”
5. **禁止**开窗期间盲目 `ezspCallback` 轮询：会刷爆 ASH、出现大量 `ZB-TX` 无 `ZB-RX`，入网 CB 丢失。UART 下 NCP 会异步推送 CB；仅在 `callbackPending=1` 时拉一次。
6. 子设备若在**别的协调器/旧网**上“可控”，对本机新 form 的网无效，必须在本机开窗后重新配对。
7. **Wi-Fi 同频干扰**：ESP32 STA 后台扫网会打 2.4GHz；开窗期间暂停 `wifi_management` 后台扫描。Zigbee 优先 ch25。
8. **入网密钥**：使用经典 `ZigBeeAlliance09` 全局 TC Link Key（非 hashed 随机）；旧 hashed 网会一次性 leave+reform（NVS `sec_v=4`）。
9. **ZB3 瞬时密钥**：开窗前必须 `importTransientKey(EUI=FF…, ZigBeeAlliance09)`（等同 bellows `pre_permit`）。缺此步时子设备会“入网失败”，主机看不到 `trustCenterJoin`。
10. **二次开窗**：开窗期内只 refresh `permitJoining`，禁止完整重入；失败路径不得提前恢复 Wi-Fi。
11. **开窗期 EMI**：暂停 Wi-Fi **后台扫描**（不 `esp_wifi_stop`，避免 ASH 抖动）；NCP `setRadioPower(20)`；TC：`ALLOW_JOINS|ALLOW_UNSECURED_REJOINS`。
28. **Step-1 精简（2026-11-17）**：开窗路径去掉全信道 energy/active RF diag。关窗后 `setPolicy(ALLOW_UNSECURED_REJOINS)`（允许已配对 rejoin）。
29. **日志实锤（2026-11-17 14:24，ch=20 / pan=0xAE6C / 120s 开窗）**：
    - UART/EZSP/开窗全成功：`NETWORK_OPENED`、`importTransientKey=0`、`permitJoining=0`、ZDO broadcast=0。
    - **根因级干扰**：开窗后 ~2s 心跳调用 `getParentChildParameters(0x0029)` 超时 → **ASH soft resync**，入网窗内链路上 RST，可能丢掉 `0x0024`。
    - 开关/灯多为 **Router**：`childCount=0` 全程正常；子设备信息只来自 `trustCenterPostJoinHandler(0x0024)`，不是 child 表。
    - 已建网 active scan 不可靠（要扫 ch20 却 `scanComplete ch=26`）。
    - **修复**：开窗期禁止 child 轮询与 ASH resync；空网且 ch≤22 时 leave+form 到 **ch=25**（避开 Wi-Fi）；开窗只听异步 CB。
30. **对齐 HA / Zigbee2MQTT ember（官方 NCP EZSP v13）**：
    - `importTransientKey` 同时导入 EUI=`00…00` + `FF…FF` + `ZigBeeAlliance09`
    - form 后 `clearKeyTable` + `setConcentrator`(HIGH_RAM)
    - 关窗：`permitJoining(0)` + `clearTransient` + rejoin-only policy
31. **反例（2026-11-17 14:49）**：`getPermitJoining(0x011F)` 超时被当成 permit=off → re-permit 风暴打挂 ASH。已禁用 `0x011F`。
32. **日志 14:58 / 15:05 实锤**：开窗成功后保活曾报 `networkState=0`（`EMBER_NO_NETWORK`）。ASH soft RST 会清 NCP **RAM** 组网态，tokens 仍在，但主机必须再发 **`networkInit`** 才能恢复；此前只 version+re-permit，协调器实际离网，灯无法入网。已修：`ash_soft_resync` → version → `networkInit` → 确认 state=2；保活若 state≠2 同样恢复后再 `permitJoining`。成功保活日志应为 `networkState=2 (joined)`。
12. **实操**：关掉知易 USB 棒/其它协调器；子设备出厂复位后紧贴面板（&lt;1m）；成功日志为 `ZB-RX join` 或 `ZB-RX childJoin`。
13. **与知易工具不是同一张网（高频误解）**：
    - PC「知易测试工具」连的是 **FE 固件 USB 棒**；`02 01` 开窗后 `02 82` 上报的灯（如 `0xF1C6`）已在该棒的网上，开关 `05 01` 也只控那张网。
    - 本板模组当前固件是 **EmberZNet NCP / ASH+EZSP**（`pan=0x9DC5 ch=25` 等），是**另一张空网**；工具里能控的灯**不会**自动出现在本板。
    - 两条路：① 关 USB 棒 → 灯具出厂复位 → 对本板开窗入网；② 或给本板模组刷知易 Host(FE) 固件，走已有 `0xFE` 路径（与工具同协议）。
14. **ASH**：开窗后只发一次 ZDO `0xFFFC`；勿再发 `0xFFFF`（会超时并弄丢后续 join CB）。开窗期内连点「搜索」禁止再发 UART。
15. **射频自检（开窗前 energy scan）**：
    - 日志 `RF diag: energy scan` → `energyScan ch=… rssi=` / `scanComplete … energy_hits= N`
    - **测法**：开窗前把**知易 USB 棒开机**并贴面板（故意开着，只为测 RX）→ 若 `energy_hits>0` 或能扫到外网 beacon → **天线/RF 接收大体正常**，问题在「灯未入本板这张网」。
    - 若棒在旁狂发而 `energy_hits=0` 且全程 ~-90dBm → **怀疑模组天线未接/RF 通路/屏蔽**，查 ZYZBP008 天线座、RF_PWREN、模组焊接。
    - 测完关棒，再出厂复位灯具对本板入网。
16. **硬件核对清单**：`GPIO_SW=1` UART 切 Zigbee；`RF_PWREN=1`；`ZY_RST=1`；`ZY_PA00=1`（勿拉低 strap）；天线 IPEX/PCB；知易棒与本板**不要同时当协调器抢灯**。
17. **上电竞态**：`bus_bridge_start` 阻塞在 `gw_start/bringup` 时若 UI「打开串口」直调 `open_uart`（`s_q==NULL`），会二次 `zigbee_boot` + FE 探测，打出 `ASH NAK` / `EZSP timeout` / 中途 `FE 01/01`。`s_bringup_busy` 串行化；ASH 已见则**禁止 FE 探测**。
18. **空闲超时**：长时间无 UART 后 `getNetworkParameters` 超时 → `ASH soft resync`（仅 ASH RST，不 HW nRST）；失败才清 `link_ok`，禁止假报 `open_uart done link=1`。
19. **建网信道**：form 前 energy scan，在 {25,20,26,15,11} 选最安静信道；开窗期 ch 上强能量含本机自噪，不据此反复 leave/reform。
20. **知易PC测试工具逆向结论（2026-11，capstone 反汇编 `ZigbeeCoordTest.exe` + v1.11 文档对照）**：
    - 工具**不直接和子设备通讯**：只向知易 USB 棒发 `0xFE` 串口帧；棒固件本身才是协调器，空口 Zigbee 由棒完成。
    - `sendFrame(buf,LEN,CMD0,CMD1,…)` @`0x414AB0`，共 110 个调用点，命令面覆盖 `01/xx SYS、02/xx NWK、03/xx ZCL透传、04/xx 组/场景、05/xx 灯控、09/xx OTA…`。
    - **入网流程 = 【0201】开网 → 出厂复位子设备 → 等收 【0282】 → 【0203】端点 → 【0204】类型 → 【0501】控制**（文档 §5.2/§5.9 与工具一致）——与本板 EZSP 实现逐条对齐，无缺失步骤。
    - TC 密钥即 `ZigBeeAlliance09`（文档 §3.2.14 明确 5A:69:67:42:65:65:41:6C:6C:69:61:6E:63:65:30:39）——本板一致。
    - 工具独有的特殊命令（本板已有等效或不需）：`02/16` 扫信道能量、`02/17` 删设备、`02/18` 指定密钥+MAC入网、`02/19` 未建网时切换入网扫描状态、`03/05` ZCL 通用透传。
    - 结论：**子设备不入本板网 ≠ 协议缺陷**；是灯未对本板发起入网（未真出厂复位 / 知易棒仍开着抢灯）。
21. **外来协调器探测**：开窗前 active scan 尝试（已建网时 NCP 会拒收 0x70，正常）；若听到 `networkFound` 且 `allowJoin=1` → 日志警告「知易棒仍开着，灯会加入它的网」。2026-11-17 实测：active scan 在已建网下也被 NCP 接受，抓到 **pan=0x0B7A @ch25 -67dBm 外来网**（=知易棒），与本板同信道。
22. **同信道冲突迁移**：若外来协调器与本板同信道且设备数为 0 → permit 前 `leave → setInitialSecurityState → form` 迁到最安静且无外来网的信道（`s_scan_foreign_mask` 参与 `ezsp_pick_quiet_form_channel` 两轮筛选）。设备>0 时不动网。
23. **ASH 超时自愈（bellows 语义）**：`ezsp_cmd` 超时 → ASH RST + 重新 version（`ash_soft_resync`）→ 重发同一帧一次；重入保护 `s_ash_retry_lock`；resync 在 mutex 外执行避免自锁。修复长空闲后首个命令超时（316s 的 `getParentChildParameters` 超时即此类）。
24. **scanComplete 解析**：EZSP v13 `scanCompleteHandler(channel, status)` = `params[0]=信道、params[1]=状态`；active scan 每个未发现网络的信道各回一条（0x0D/0x12/0x14/0x15/0x16/0x1A = ch13/18/20/21/22/26），energy scan 只回最后一条。
25. **`silicon-zigbee`（板端 GTK3 可用工具，`e:\module\zigbee\silicon-zigbee`）**：纯知易 FE 主机实现（`silicon_gui.c`），语义与本板 FE 路径逐字节一致——开网 `02/01` dur=60、入网 `02/82`(nwk[2]+mac[8]+dtype[1]=11B)、端点 `02/03`、类型 `02/04`、开关 `05/01`(01/00/02)、调光 `05/02`(move2levelWithOnOff+400ms)、查态 `05/05`。该工具跑通的前提是**对端运行知易 Silicon host 固件**；本板模组出厂固件是 EmberZNet NCP(ASH)，除非刷知易固件，否则 FE 帧对它无效。工程已内置协议自动探测：若模组刷为知易固件，`probe_version()` 的 `FE 01/01` 会得到 ACK，整条 FE 路径自动接管。
26. **两条产品路线**：A) 维持 EmberZNet NCP + 本板 EZSP 主机（现网 pan/EPID 随迁移，`ZigBeeAlliance09`，开窗+出厂复位入网）；B) 给模组刷知易 Silicon host 固件 → 本板变"USB棒"，与 PC 工具/GTK 工具 100% 同行为。B 路线代码零改动即可点亮（协议自动探测），需向知易索取模组固件。
27. **bellows 配置对齐（2026-11-17，官方固件的参考主机 `github.com/zigpy/bellows` 实源比对）**：bellows 启动必设 `DEFAULT_CONFIG_COMMON`，本板此前只设了 securityLevel/maxChildren 两项。现已全量对齐：`STACK_PROFILE=2`（**ZigBee 3.0 beacon 栈档案——ZB3 灯可能拒绝加入 stack profile 1 的网，这是与知易棒(固件内置 ZB3)的关键差异**）、`KEY_TABLE_SIZE=4`（TC 链路密钥槽）、`TRUST_CENTER_ADDRESS_CACHE=2`、`ADDRESS_TABLE=16`、`MULTICAST_TABLE=16`、`INDIRECT_TRANSMISSION_TIMEOUT=7680`、`APPLICATION_ZDO_FLAGS=0x03`、`PACKET_BUFFER=255`。配置需在离网态设置 → 0 设备时**一次性 leave+reform**（NVS `prof2` 标记）在 permit 前自动执行；外来网同信道迁移复用同一 `ezsp_reform_network`。安全 bitmask 增加 `NO_FRAME_COUNTER_RESET`（bellows `zha_security` 同款）。

注意：EZSP 异步 CB 与命令 RSP **共用 seq**；必须按 `frame_id` 锁存 RSP，否则会把 `0x90`/`0x9C` 误当成 `form`/`permit` 失败并错误重试。

---

## 3. 分层与文件

| 层 | 文件 | 职责 |
|----|------|------|
| 协议 | `app_zigbee_gw_proto.h` / `app_zigbee_gw_frame.*` | 知易帧常量与编解码 |
| 驱动 | `app_zigbee_gw.c` | UART 会话、入网表、OnOff/Level |
| 点表 | `app_zigbee_map*` | 绑定 + `classify` + `rebuild_model` |
| 桥 | `app_bus_bridge.c` | 写队列 / permit / discover / bind_device / 温湿度轮询 |
| 自动化 | `app_zigbee_auto.*` | 遗留全局规则（默认关）；新逻辑见情景包 |
| 情景包 | `app_zigbee_scene.*` | 每情景关联设备 + 门磁/环境触发（NVS）；`load_nvs` 禁止调 `find()`（会递归 `init` 撑爆栈） |
| 组网 UI | `hub_zb_ui.c` | 搜索入网、分类列表、选房分配 |
| 房间 UI | `hub_room_ui.c` | 仅显示有设备的房间 Tab；房间全开/全关 |
| 情景 UI | `hub_pages_common` | 列表→`SCENE_EDIT` 配设备/触发/阈值 |

---

## 4. UI 规则（产品）

1. **无演示控件**：`hub_model_init` 在 `ZIGBEE_GW` 下不预置灯/空调 Demo。  
2. **map 驱动**：仅 `short_addr!=0` 的绑定生成房间控件；NVS 持久化默认开。  
3. **分类**：HA `device_id` → 灯 / 调光灯 / 插座 / 开关（`app_zigbee_classify`）。  
4. **空房间不显示**：房间 Tab、首页房间格只画 `hub_model_room_has_devices`；全空则 CTA「去 Zigbee 组网」。  
5. **组网页**：状态卡 → 打开网络/刷新 → 入网横幅 → 设备卡（图标+MAC+全开/全关；多路 `L1…` 芯片点按切换）→ 点选后分配面板（类型芯片 + 房间）。
6. **设备模型（非端点模型）**：一行一台设备；`endpoint=0` 整机。房间控件按 **tile 尺寸自适应**：HALF 紧凑单行+芯片；SINGLE/TALL 大字号/完整开关键对；彩灯 HALF 仅 RGB、大卡加暖白。
7. **房间控件类型布局**：按端点/功能单位预算分页（见 `hub_room_subpage_count` / `layout_page_items`）；FULL 控件独占整行，其余 HALF 配对，溢出下一页。
8. **关窗后 DENY 勿合并**：`decision=2` 勿做 MAC merge。关窗 **一次性** `permitJoining(0)+TC ALLOW_UNSECURED_REJOINS`（**禁止**反复 ZDO `Mgmt_Permit_Joining(0)`——会触发 NETWORK_OPENED/CLOSED 风暴挤占空口，导致 ZCL 超时/延迟）。控制经 `resolve_nwk`。
9. **彩灯**：`HUB_W_RGB` = 开关 + 亮度滑条 + 红/绿/蓝/暖白预设（ZCL Level + Color Control 0x0300）。状态轮询默认 8s，入网窗口内跳过轮询；**控制突发期**（队列非空 / 写后 ~2.5s / 情景 hold ~6s）也跳过轮询，并对同 `(addr,ep,cmd)` 写合并为最新值，TX 间隔 ~100-160ms（队列深时拉长），多 EP 扇出 ~70ms；sendUnicast 遇 0x72 重试一次，避免 ZCL read 超时挤占空口。预设芯片按当前 hue 高亮选中。
9b. **情景编辑撕裂**：编辑中只改 RAM；离开后先 `rebuild` 下一页，再 `flush` → 低优先级 `zb_sc_nv` 任务延迟 ~280ms 写 NVS（禁止在 LVGL 路径 `nvs_commit`）。`sync_map` 同样走后台。
9b2. **房间分页预算**：HALF=1 / FULL(RGB·多路EP·空调·窗帘)=2，页容量 6；超预算左右翻页。`hub_room_subpage_count` 按单位打包。

9c. **首页/房间温湿度字号**：数值用 `hub_font_clock()`，单位（`°C` / `%RH`）用 `hub_font()`（clock 缺 °）；ENV 数值对必须用 `SIZE_CONTENT` 行，勿嵌套 `mk_flex_row`（`LV_PCT(100)` 会重叠）。LVGL 未订阅 TWDT 时勿 `esp_task_wdt_reset`。
9c2. **Wi-Fi 关断**：开关须 `wifi_management_stop_user()`（`esp_wifi_stop` + NVS `wifi_cfg/en`），不能只 `disconnect`（`is_started` 仍真）。设置页「功能开关」按编译项启停 MQTT/RS485；Zigbee 本产品仅显示状态。
9c3. **房间多路/RGB 可点**：多路开关按路分行 `[Ln][开][关]`（>3 路改芯片 wrap）；RGB 在 TALL 只保留亮度+预设，色相/饱和仅 SINGLE；滑条 `ext_click_area`，预设 `ROW_WRAP`，避免裁切重叠导致无法点击。
9d. **后台轮询**：日志中周期性 `ZCL OnOff/Level read` 是 `bus_bridge` 状态轮询（非用户点击）。死节点连续失败 → 60s backoff；轮询默认 8s；控制突发期跳过。
9e. **情景与 map 同步**：情景设备以 `short_addr` 为主键（NVS v3）；`rebuild_model`/绑定 后 `scene_sync_map` 重绑 room/slot，避免换房/压缩槽位后控不到。
9f. **RGB**：色相/饱和滑条 + 暖/中/冷色温 + 识别闪烁（最多 2 次；空口忙时跳过，避免堵住 worker）。
9g. **情景自动防抖**：仅同包 debounce 2s + 已激活则跳过；**禁止**全局 cooldown（否则门磁关/无人触发的 away 会被 home 压掉）。`scene_run` 先 `hold_air` 再入队。

9h. **ASH 恢复节流**：soft-resync 期间 `s_ash_resync_busy` 拒绝并发 EZSP；resync cooldown 10s；超时的 sendUnicast 不再自动重发；NAK 仅近距 adopt + 暂停 ZDO。
9i. **prune / 刷新列表**：后台只清未绑定市电幽灵；UI「刷新列表」`include_bound=true` 探测离线市电（含已分配房间），无应答则删表+清 map，房间控件随 `rebuild_model` 更新。map seed 不得把设备标 online。睡眠传感器不探测。
10. **入网窗 ASH 稳定**：
    - **禁止**对 ACK 盲目 `frm_tx=ack_num`（过期 ACK 回退会复制帧号 → 整窗 UART 静默超时）。
    - 开窗期 timeout：先 nudge；连续 2 次失败才 soft-resync，且 resync **必须**先 bellows config + addEndpoint 再 `networkInit`（否则 `0x93` 假掉网）。
    - 假 `NETWORK_CLOSED` 且窗未到期 → 自动 re-permit。
    - 共存：入网只停 Wi-Fi **扫描**，不 `esp_wifi_stop`（避免开窗中途系统抖动）。
11. **设备表持久化**：主机 `s_devs[]` 存 NVS（`zb_gw/devs`）；重启后恢复 + 从 map 绑定补种 + 从空口 ZCL 流量学习。NCP 侧密钥本来就在 token 里——**市面网关也不会要求已配对设备每次复位重配**。

---

## 5. 协调器使用流程（知易工具 ↔ 本板 EZSP）

产品侧 UART0 @115200。PC「知易测试工具」连的是 **FE 固件** 协调器；本板模组是 **EmberZNet NCP（ASH/EZSP）**。  
**流程语义相同，帧格式不同**——工具上已入网可控的设备，不会自动出现在本板新 form 的网上，须对本机重新开窗配对。

### 5.1 知易工具实测（FE @115200）

| 步 | 工具操作 | 发送 | 接收要点 |
|----|----------|------|----------|
| 1 | 打开网络 | `FE … 02 01 … 3C`（60s） | LOCAL `02 41` status=0 |
| 2 | 查端点 | `FE … 02 03 … C6 F1`（NWK=`0xF1C6`） | `02 43` → REMOTE `02 83`：端点总数 1，列表 `01` |
| 3 | 查 MAC | `FE … 02 06 … C6 F1 … 00 00` | `02 46` → `02 86`：MAC `B6 43 CA C0 BD 38 C1 A4` |
| 4 | 开/关灯 | `FE … 05 01 … C6 F1 01 … 01/00`（**EP=0x01**） | `05 41` → `05 81` / `05 8A` |

### 5.2 本板 EZSP 对应

| 步 | 知易 | EZSP / 本工程 |
|----|------|----------------|
| 开网 | `02/01` | `permitJoining` + ZDO `Mgmt_Permit_Joining` |
| 入网 | `02/82` | `trustCenterJoinHandler`（带 NWK+MAC） |
| 端点 | `02/03`→`02/83` | ZDO `Active_EP_req/rsp` |
| MAC | `02/06`→`02/86` | ZDO `IEEE_addr_req/rsp`（入网时已有 MAC，再确认并列表） |
| 类型 | `02/04`→`02/84` | ZDO `Simple_Desc_req/rsp` |
| 控灯 | `05/01` EP=`0x01` | `sendUnicast` ZCL OnOff；**产品默认 ep=0 扇出到全部 Active_EP**（多路整机开关） |
| 调光 | `05/02` | ZCL Level(0x0008) cmd `0x04` Move-to-Level(带OnOff) |
| 读状态 | `05/05`/`05/06` | ZCL Read Attributes(0x0006/0x0008, attr 0)，回 `readRsp`/`report` 解析 |

期望日志顺序：`ZB-RX join` → `端点总数/列表` → `设备：0x…. 的MAC为：…` → `device ready … ctrl_onoff`。

---

## 6. 验证清单

1. 上电：空首页 CTA；`Zhiyi proto OK`；日志可见 `TX`/`RX` hex  
2. 组网页 → 搜索入网 60s → `join 0x….` → `GET_EPS` → `eps … count=` / `ep[0]=0x01` → `simple … device=`  
3. 点选 → 选客厅 → 房间页出现控件，可开关/调光（`0501`）  
4. 未分配房间不出现在 Tab / 首页格  
5. 重启后绑定仍在（NVS）  

---

## 7. 与中性 SDK

| 项 | 中性 | 本工程 `_zb_gw` |
|----|------|----------------|
| UART0 | RS485 | Zigbee |
| hub_model | 演示控件 | 空，由 map 重建 |
| 网关页 | 假点表 | Zigbee 组网 |
