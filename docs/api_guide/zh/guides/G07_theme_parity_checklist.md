# G07 — 主题对齐清单（以当前改动为参考）

> 用途：把**本轮已落地的产品改动**同步到其它 `ui/themes/<id>/`。  
> 参考主题：**slate**（已完整对齐），**bloom / sand**（房间图标已对齐）。  
> 共享页（设置 / 房间控件 / 总线）改一次即可，**不必**每个主题再抄一遍。

---

## 0. 改动分层（先看这里）

| 层级 | 路径 | 要不要改主题目录？ |
|------|------|-------------------|
| **A. 共享 Hub UI** | `main/hub_ui/**` | **否** — 所有主题共用 |
| **B. SPIFFS 图标** | `spiffs_image/icons/nt/*.png` | **否** — 烧录 storage 后全局生效 |
| **C. 主题首页** | `ui/themes/<id>/home.c` | **是** — 每套主题各自改 |
| **D. 主题壳** | `ui/themes/<id>/{boot,theme_local}.c` | 多数已具备 `NETWORK` / `SENSOR_CAL`；仅缺路由时补 |

**原则：** 业务逻辑、控件布局、图标枚举放共享层；主题只负责首页构图与点击跳转。

---

## 1. 共享层改动摘要（已完成，主题勿重复实现）

### 1.1 图标系统 — `main/hub_ui/core/hub_icons.*`

| 项 | 说明 |
|----|------|
| 加载路径 | 仅 `S:/icons/nt/<name>.png`（SPIFFS） |
| 回退 | **禁止**再用 `LV_SYMBOL_*` 冒充图标；缓存未命中则空白 wrap |
| 房间 | `hub_ico_for_room(0..3)` → living / bed / kitchen / study |
| 协议 | `hub_ico_for_proto(id)` → `rs485` / `mqtt` / `wifi` / 其它→`bus` |
| 语言 | `HUB_ICO_LANG` → `lang.png`（A/中） |
| 新增枚举 | `HUB_ICO_LANG`、`HUB_ICO_ROOM_*`、`HUB_ICO_RS485`、`HUB_ICO_MQTT` |

### 1.2 房间控件布局 — `main/hub_ui/pages/hub_room_ui.c`

按页内控件数量选槽位（与 Smart-LVGL `lv_nt_slot` 对齐）：

| 数量 n | 槽位 | 含义 |
|--------|------|------|
| 1 | `ROOM_TILE_SINGLE` | 单个 · 全页 |
| 2 / 3 | `ROOM_TILE_TALL` | 二分 / 三分 · 整行宽 |
| 5 的第 0 个 | `ROOM_TILE_WIDE` | 顶栏通栏 |
| 4 / 5其余 / 6 | `ROOM_TILE_HALF` | 四分 / 六分 · 半宽 |

`tile_metrics()` 统一 badge / ico / 电源钮 / 步进 / 滑条高度。主题**不要**再写一套控件密度。

### 1.3 设置 / 总线 / 日程 — `hub_pages_*.c`

| 页面 | 改动 |
|------|------|
| 设置 | 语言行用 `HUB_ICO_LANG`；触控音等仍用 SPIFFS 图标 |
| 总线 Gateway | `hub_ico_for_proto()`：485→`rs485.png`，MQTT→`mqtt.png` |
| 传感校准 | `HUB_ROUTE_SENSOR_CAL` + `drop`/`gauge` 图 |
| 网络 | `HUB_ROUTE_NETWORK` |
| 默认语言 | `hub_ui.c`：`lang_zh = false`（英文默认） |
| 工程编辑 | 类型/MB 以 `app_modbus_map_config.h` 为准；UI 编辑由 Kconfig 关闭 |

### 1.4 SPIFFS 关键图标文件（节选）

```text
spiffs_image/icons/nt/
  roomLiving.png roomBed.png roomKitchen.png roomStudy.png home.png
  lang.png shutter.png curtain.png snow.png heat.png fan.png bulb.png
  wifi.png wifiOff.png shield.png power.png drop.png gauge.png
  rs485.png mqtt.png link.png bus.png cog.png clock.png bright.png ...
```

转换脚本：`tools/_replace_hub_icons.py`（白底黑底 → 96×96 RGBA mask）。  
**烧录必须带 storage 分区**，否则图标空白。

---

## 2. 主题首页必须对齐的清单（改 `home.c`）

对每个 `ui/themes/<id>/home.c` 逐项核对：

### ✅ Checklist

- [ ] **Wi‑Fi 入口** → `HUB_ROUTE_NETWORK`（不要停在 Gateway 或空回调）
- [ ] **气候 / 温湿度卡片** → `HUB_ROUTE_SENSOR_CAL`（不要进旧 climate 或无效页）
- [ ] **已移除电源大卡片** → 首页不再放 Power 整块；腾出的空间给气候或房间网格
- [ ] **四个房间图标** → `hub_ico_for_room(i)`，尺寸建议 **24**（与 slate/bloom/sand 一致）
- [ ] **房间点击** → 仍走原有 `room_cb` / `HUB_ROUTE_ROOM`
- [ ] **Wi‑Fi 状态图标** → `HUB_ICO_WIFI` / `HUB_ICO_WIFI_OFF`（SPIFFS）
- [ ] `#include "hub_icons.h"`、`hub_climate_offset.h`（若显示校准后温湿度）

### 参考片段（slate）

```c
/* Wi‑Fi → 网络页 */
lv_obj_add_event_cb(wifi, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_NETWORK);
hub_ico_add(wifi, m->protos[3].ok ? HUB_ICO_WIFI : HUB_ICO_WIFI_OFF, p->accent, 20);

/* 气候 → 传感校准 */
lv_obj_add_event_cb(clim, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_SENSOR_CAL);

/* 四房间：按房间换图标，统一 24px */
for (int i = 0; i < 4; i++) {
    ...
    hub_ico_add(b, hub_ico_for_room(i), p->accent, 24);
    lbl(b, hub_model_room_name(i), p->t1, hub_font());
}
```

房间索引约定：

| i | 房间 | 图标文件 |
|---|------|----------|
| 0 | 客厅 | `roomLiving.png` |
| 1 | 主卧 | `roomBed.png` |
| 2 | 厨房 | `roomKitchen.png` |
| 3 | 书房 | `roomStudy.png` |

### 图标尺寸约定（主题侧）

| 位置 | 建议 px | 说明 |
|------|---------|------|
| 首页房间卡 | **24** | 新旧主题统一，避免「新图特别大」 |
| 顶栏 Wi‑Fi | 18～22 | 随主题密度微调即可 |
| 快捷栏 quickbar | 跟随 `theme_local.c`（多为 14～20） | 勿盲目加大 |
| 设置行 badge | 36 / ico 18 | 在 `hub_pages_life.c`，主题不用改 |

---

## 3. 各主题当前状态

| 主题 | NETWORK | SENSOR_CAL | 去电源 | `hub_ico_for_room` | 备注 |
|------|---------|------------|--------|-------------------|------|
| **slate** | ✅ | ✅ | ✅ | ✅ @24 | **参考实现** |
| **bloom** | ✅ | ✅ | ✅ | ✅ @24 | badge 40×40 |
| **sand** | ✅ | ✅ | ✅ | ✅ @24 | badge 44×44 |
| forest | ✅ | ✅ | （布局本无电源块） | ❌ 无四宫格房间图标 | 场景流布局，按需加图标 |
| pulse | ✅ | ✅ | ✅ | ❌ 仅文字 Z1–Z4 | 建议补 `hub_ico_for_room` |
| zen | ✅ | ✅ | — | ❌ 单房间焦点 | 按设计补图标 |
| metro | ✅ | ✅ | — | ❌ | 列表式，按需 |
| dusk | ✅ | ✅ | — | ❌ | 控件条布局 |
| ink | ✅ | ✅ | — | ❌ | 侧栏布局 |
| ocean | ✅ | ✅ | ✅ | ❌ 底栏仍 `HUB_ICO_HOME` | 底栏「房间」可保留 HOME；若有房间格再换 |

> 「去电源」：指首页不再放独立 Power 大卡。若主题本来就没有，标为「—」。

---

## 4. 改其它主题的推荐步骤

1. 打开参考：`ui/themes/slate/home.c`  
2. 打开目标：`ui/themes/<id>/home.c`  
3. 搜 `HUB_ROUTE_` / `hub_ico_add` / `Power` / `HUB_ICO_HOME`  
4. 按 §2 Checklist 改跳转与房间图标；**不要**复制 slate 的整页布局，只对齐行为与图标 API  
5. 确认 `boot.c` 已 `case HUB_ROUTE_NETWORK` / `SENSOR_CAL`（十套主题目前均已具备）  
6. 编译 + 烧录 **app + storage**  
7. 目视：首页四房间图不同；点气候进校准；点 Wi‑Fi 进网络；总线页 485/MQTT 图正确  

---

## 5. 主题不要改、改了也无效的内容

| 内容 | 原因 |
|------|------|
| 房间内控件 1/2/3/6 分布局 | 在 `hub_room_ui.c`，与主题无关 |
| 设置语言 A/中 图标 | 在 `hub_pages_life.c` |
| 总线 485 / MQTT 图标 | 在 `hub_pages_common.c` + SPIFFS |
| Modbus 点表类型/地址 | `app_modbus_map_config.h` |
| 图标 PNG 像素本身 | 改 `spiffs_image/` 后重烧 storage |

---

## 6. 相关文件速查

```text
# 共享
main/hub_ui/core/hub_icons.h|.c
main/hub_ui/pages/hub_room_ui.c
main/hub_ui/pages/hub_pages_life.c      # 设置 / 语言
main/hub_ui/pages/hub_pages_common.c    # 总线 Gateway
main/app/app_modbus_map_config.h
spiffs_image/icons/nt/
tools/_replace_hub_icons.py

# 主题（按套改 home）
ui/themes/slate/home.c     ← 参考
ui/themes/bloom/home.c
ui/themes/sand/home.c
ui/themes/<other>/home.c
```

---

## 7. React 前端镜像（`lvgl-front/`）

固件 slate 行为已在 React 预览中对齐（仓库上级 `lvgl-front/`，非 customer_sdk 内）：

| React 文件 | 对齐内容 |
|------------|----------|
| `lvgl-theme-hubs.jsx` → `ThemeHubSlate` | WiFi→`network`；全宽气候→`sensor_cal`；去 Power；四房间分图标 |
| `lvgl-theme-hubs.jsx` → `ThemeHubSand` | 四房间可滚；WiFi→`network`；气候→`sensor_cal` |
| `lvgl-icons.jsx` | `roomLiving/Bed/Kitchen/Study`、`lang`、`mqtt`、`rs485`、`forRoom`/`forProto` |
| `lvgl-basic-pages.jsx` | 语言 A/中；传感校准页 `TplSensorCal` |
| `lvgl-hub-app.jsx` | 默认 `lang: en`；总线按协议选图标；路由 `sensor_cal` |
| `lvgl-widgets.jsx` | Switch 与 Dimmer 同构：顶栏 badge\|pwr → 标题\|ON/OFF |

## 8. 自检口令（给 AI / 同事）

> 对照 `docs/api_guide/zh/guides/G07_theme_parity_checklist.md`，把主题 `<id>` 的 `home.c` 对齐 slate：NETWORK、SENSOR_CAL、去电源卡、`hub_ico_for_room(i)`@24；不要改 `hub_room_ui` 布局与 SPIFFS 文件名。React 预览改 `lvgl-front/`。
