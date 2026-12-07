# AI-Assisted Secondary Development

> When using Cursor, ChatGPT, Copilot, or similar tools on this SDK, prepare **context** and **prompts** as described here. That sharply reduces mistakes such as blocking Modbus inside LVGL callbacks or inventing conflicting pin maps.

---

## 1. Why feed the docs to the AI

This SDK is **fully open source**, but still layered by ownership:

| Prefer for product work | Touch when needed |
|-------------------------|-------------------|
| `main/`, `ui/themes/`, `spiffs_image/`, `main/app/` | `components/board_bsp` (hardware) |
| `hub_model` / `hub_ui` APIs, map `app_modbus_map_config.h` | `cloud_wifi` / `bt_ctrl` protocol code |
| Integrated bridge `app_bus_bridge*` | Pins via [BOARD_PINOUT.md](../../BOARD_PINOUT.md) |

If the model only skims source without docs, it often:

- Calls `app_modbus_write_single` directly from a button callback (freezes touch)
- Bypasses `hub_model` and only updates `lv_label`
- Invents GPIO macros that conflict with the published pin map
- Asks you to “copy the example” even though map + bridge are already integrated

**Correct approach:** make the AI read the listed docs and headers first, then state the task.

---

## 2. Recommended customer workflow

```text
① Pick a direction (G00) → ② Open the matching guide (e.g. G01)
 → ③ Attach AI_CONTEXT + related markdown/headers
 → ④ Use a prompt template from this page
 → ⑤ Human review: prefer open layer? thread-safe?
 → ⑥ Validate on hardware
```

| Step | You | AI |
|------|-----|-----|
| Goal | Choose G01–G05 | — |
| Context | `@` docs and headers | Learn constraints |
| Plan | Paste a template | File-level change plan |
| Code | Confirm the plan | Prefer `main/` / `ui/themes/` / map |
| Review | Red-line checklist | Fix per your feedback |

---

## 3. Files to attach (by scenario)

### 3.1 Always useful

| File | Why |
|------|-----|
| `docs/api_guide/en/AI_CONTEXT.md` | One-page constraint card |
| `docs/api_guide/en/00_secondary_dev.md` | Mental model |
| `main/app/app_api.h` | Open API umbrella |
| `components/hub_core/include/hub_model.h` | State machine API |

### 3.2 Modbus + RS485 + LVGL (most common)

Also attach:

- `docs/api_guide/en/guides/G01_modbus_rs485_lvgl.md`
- `docs/api_guide/en/10_gpio_rs485.md`
- `docs/api_guide/en/11_modbus.md`
- `docs/api_guide/en/14_gui_task.md`
- `main/app/app_rs485.h`, `app_modbus_rtu.h`
- `main/app/app_modbus_map_config.h`, `app_bus_bridge.h`
- (Optional) `main/app/examples/app_bus_bridge_example.c` — minimal reference only

### 3.3 Cloud / BLE / gateway

| Direction | Extra docs |
|-----------|------------|
| MQTT cloud panel | G02, `wifi_bemfa_client.h`, `wifi_management.h` |
| BLE | G03, `bt_management.h`, `app_coexist.h` |
| Ethernet gateway | G04, `board_ethernet_ch390.h` |
| Whole-home fusion | G05, G00 |

In Cursor use `@file` / `@folder`; elsewhere paste `AI_CONTEXT.md` plus the relevant chapters.

---

## 4. Prompt templates (copy-paste)

### Template A — Panel controls a Modbus light

```text
You are an ESP32-S3 + LVGL Customer SDK secondary-dev assistant.
Obey docs/api_guide/en/AI_CONTEXT.md red lines.

Goal: touch toggle living-room light → RS485 Modbus write slave 1 reg 0 (0/1).

Requirements:
1. Prefer editing main/app/app_modbus_map_config.h; bridge is already in app_bus_bridge.c and started by default
2. LVGL/theme callbacks only hub_model + app_bus_bridge_notify_widget; never app_modbus_* in callbacks
3. Edit main/ and ui/themes/ (and the map); do not invent pin macros; pins follow BOARD_PINOUT.md
4. Deliver: file list, sample map row, theme callback snippet

Output a change plan first; wait for my OK before writing code.
```

### Template B — Theme / UI only

```text
Based on Customer SDK Hub themes (see 15_hub.md).
Goal: rename a home button to “Leave home”, call apply_scene("away") and hub_ui_refresh.
Edit only ui/themes/<current>/; do not touch bus or network.
First say which file and which callback.
```

### Template C — Bus bring-up failure

```text
Device: Customer SDK, app_rs485_init(NULL) done, modbus_read_holding fails.
Console may still own UART0. Give a checklist from 10_gpio_rs485.md / 20_faq
(DE, A/B, baud, console conflict, slave address).
Do not invent pins or bypass app_rs485 to poke UART directly.
```

### Template D — MQTT + same Modbus path

```text
With the integrated app_bus_bridge / map, make Bemfa MQTT toggles share
app_bus_bridge_notify_widget or post_write with touch.
Read G02, G05, wifi_bemfa_client.h. Name the hook points.
Never block network or Modbus on the LVGL thread.
```

### Template E — Force docs-first answers

```text
Before answering, list the repo doc paths you will rely on (must include AI_CONTEXT.md).
If docs conflict with general knowledge, prefer this repo’s docs.
Do not use esp32_s3_frame ui_testbench_* APIs.
```

---

## 5. Red-line checklist (human or AI review)

| # | Check | Pass criteria |
|---|-------|---------------|
| 1 | Scope | Prefer `main/`, `ui/themes/`, `spiffs_image/`, map, docs; BSP only for HW port |
| 2 | State source | Device state via `hub_model_*`; refresh via `hub_ui_refresh` / `gui_task_post_lvgl` |
| 3 | Bus thread | No long `read`/`transact`/`modbus_*` inside LVGL callbacks |
| 4 | API source | Includes from `app_*.h` / public `components/*/include` |
| 5 | Open components | No invented undeclared symbols; pins match `BOARD_PINOUT.md` |
| 6 | UART | Console vs RS485 UART assignment explained |
| 7 | Map/bridge | Prefer `app_modbus_map_config.h` + `notify_widget`; do not also link the example bridge |

---

## 6. How docs map to AI usage

| Doc type | AI use |
|----------|--------|
| `AI_CONTEXT.md` | System prompt / pinned constraints |
| `00_secondary_dev.md` | Architecture explanation |
| `guides/G*.md` | Task playbook |
| `10/11/14/15_*.md` | API detail + anti-patterns |
| `A_headers.md` | Stop invented header paths |
| `app_modbus_map_config.h` / `app_bus_bridge.*` | Default product wiring |

When maintaining docs: hard-code repo-relative paths, pair good/bad snippets, keep G01-level steps copyable as AI tasks, put red lines in AI_CONTEXT first.

---

## 7. Cursor tips

1. Use Chat for plans, Agent for edits; plan before code  
2. Start with `@docs/api_guide/en/AI_CONTEXT.md` + `@guides/G01...`  
3. Ask AI: “list files to change; prefer map + theme; do not invent pins”  
4. Have AI self-check against section 5  
5. For “no reply on bus”, check FAQ before letting AI rewrite pins  

---

## 8. Related links

| Doc | Role |
|-----|------|
| [AI_CONTEXT.md](./AI_CONTEXT.md) | One-page card (feed first) |
| [Prompt cheat sheet](./guides/G06_ai_prompts.md) | Short prompts |
| [Secondary-dev start](./00_secondary_dev.md) | Human overview |
| [G00 directions](./guides/G00_directions.md) | Product shapes |
| [G01 hands-on](./guides/G01_modbus_rs485_lvgl.md) | Modbus + LVGL |
