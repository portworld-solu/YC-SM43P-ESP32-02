# Documentation index

Three doc tracks — pick one path so materials do not overlap.

```text
docs/
├── README.md                 ← you are here
├── ARCHITECTURE_EN.md        ← English architecture map (start here if new)
├── THEME_SECONDARY_DEV.md    ← secondary-dev overview (Chinese)
├── THEME_SECONDARY_DEV_EN.md ← secondary-dev overview (English)
├── CUSTOMER_API_GUIDE.md     ← short API pointer
├── LAYERED_SDK.md            ← component layout (all open source)
├── BOARD_PINOUT.md           ← panel / RGB / NCA9555 / CH390 / Zigbee / ALS pins
├── BOARD_YC_S3_02_ADAPT.md   ← YC-S3-02 电路变更与 Zigbee/光感/红外适配
├── PRODUCT_ZB_GW_OVERVIEW.md ← ★ 本工程 vs 中性 SDK：差异 / 改动 / 合回边界
├── ZIGBEE_GUIDE.md           ← ★ Zigbee 功能 / 入网 SOP / 踩坑与对策
├── ANALYSIS_OPTIMIZATION.md  ← 新建工程原因、冲突分析与优化点
├── DEV_API.md                ← ★ 开发 API 全集（YC-S3-02 / 对齐测试台）
├── ESPHOME_HOMEASSISTANT_GUIDE.md ← ESPHome / Home Assistant 对接（中文）
├── api_guide/                ← chapter manuals + scenario guides G00–G07
└── user_notes/SM43P-ESP32/   ← field SOP (ZH / EN pairs)
```

---

## English quick path

1. [ARCHITECTURE_EN.md](./ARCHITECTURE_EN.md) — what each folder is for  
2. [THEME_SECONDARY_DEV_EN.md](./THEME_SECONDARY_DEV_EN.md) — build, themes, RS485, FAQ  
3. [api_guide/en/README.md](./api_guide/en/README.md) — APIs and hands-on guides  
4. [BOARD_PINOUT.md](./BOARD_PINOUT.md) — hardware pins  

Field / flash SOP (EN): [user_notes/SM43P-ESP32/en/00_How_to_use_this_notebook.md](./user_notes/SM43P-ESP32/en/00_How_to_use_this_notebook.md)

---

## Who should read what

| Reader | Start | Goal |
|--------|-------|------|
| Field / test / unbox | [user_notes/SM43P-ESP32/README.md](./user_notes/SM43P-ESP32/README.md) | Flash, verify, feature list |
| Secondary-dev engineer | [THEME_SECONDARY_DEV.md](./THEME_SECONDARY_DEV.md) / [EN](./THEME_SECONDARY_DEV_EN.md) | What to change, build, themes, buses |
| API / Modbus hands-on | [api_guide/zh/README.md](./api_guide/zh/README.md) / [en](./api_guide/en/README.md) | Chapters + G01 Modbus |
| AI (Cursor) assist | [api_guide/en/AI_CONTEXT.md](./api_guide/en/AI_CONTEXT.md) | Constraints + prompts |
| 本工程 vs 中性 SDK | [PRODUCT_ZB_GW_OVERVIEW.md](./PRODUCT_ZB_GW_OVERVIEW.md) | 定位、差异表、**Zigbee 工作方式 §4**、合回原则 |
| Zigbee 网关联调 | [ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md) | 启用、入网、踩坑、稳定性红线 |
| Home Assistant / ESPHome | [ESPHOME_HOMEASSISTANT_GUIDE.md](./ESPHOME_HOMEASSISTANT_GUIDE.md) | MQTT 对接、外围 ESPHome、勿整机刷 ESPHome |
| Code layout | [../main/STRUCTURE.md](../main/STRUCTURE.md) · [ARCHITECTURE_EN.md](./ARCHITECTURE_EN.md) | Folders and ownership |

---

## How the three tracks differ

| Material | Style | Avoid writing |
|----------|-------|---------------|
| **user_notes** | Task SOP: prepare → act → troubleshoot | Architecture essays, API dumps |
| **THEME_*** | Engineer overview + links | Step-by-step screenshots |
| **api_guide** | APIs, thread rules, scenario guides | Unbox screenshots |

After a code change: update THEME for “where to edit”, user_notes for “how to click”, api_guide for “which function / which thread”.

---

## Code ↔ docs

| Topic | Code |
|-------|------|
| Theme / re-skin | `ui/themes/<id>/` |
| Settings / sensor calib UI | `main/hub_ui/pages/`, `features/` |
| Navigation / swipe | `main/hub_ui/core/hub_nav.c` |
| Zigbee 网关 | `main/app/app_zigbee_*` · `app_bus_bridge*` · [ZIGBEE_GUIDE.md](./ZIGBEE_GUIDE.md) |
| RS485 / Modbus / 点表 | `main/app/app_rs485*` · `app_modbus_*` · `app_modbus_map_config.h` · `app_bus_bridge*` |
| AHT20 calibration | `main/board/aht20_calib.h` |
| Display / touch / expander | `components/board_bsp/` |
| Wi‑Fi / MQTT | `components/cloud_wifi/` |
| BLE / Mesh | `components/bt_ctrl/` |
