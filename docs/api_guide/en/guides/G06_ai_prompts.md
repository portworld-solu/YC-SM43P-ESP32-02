# G06. AI prompt cheat sheet

Use with [AI-assisted development](../AI_DEV.md) and [AI_CONTEXT.md](../AI_CONTEXT.md). Replace `…` with your concrete goal.

---

## 1. Session opener (recommended every time)

```text
Please read and obey @docs/api_guide/en/AI_CONTEXT.md .
This repo is Customer SDK (all components are editable source).
Prefer main/, ui/themes/, and the Modbus map; do not use ui_testbench APIs;
never block Modbus/network inside LVGL callbacks.
```

---

## 2. Short prompts by direction

**Modbus light control**

```text
Follow @docs/api_guide/en/guides/G01_modbus_rs485_lvgl.md ,
prefer editing app_modbus_map_config.h; bridge is integrated and started by default.
Theme callback: hub_model toggle → app_bus_bridge_notify_widget(room,slot).
List files first.
```

**Theme reskin only**

```text
Edit only ui/themes and spiffs_image. See @docs/api_guide/en/15_hub.md
and @docs/api_guide/en/16_icons.md . Goal: …
```

**MQTT + same bus**

```text
Integrated bus_bridge / map already exists. Read G02/G05 so cloud on/off
shares notify_widget or post_write with touch.
```

**BLE point**

```text
Override bt_management_apply_set_state, update hub_model, optional notify_widget / post_write.
Wrap scans with app_coexist_before/after_ble_scan. See G03.
```

**Build / link errors**

```text
Analyze the log; prefer A_headers and CMakeLists;
do not invent undeclared symbols or conflicting pin macros.
```

---

## 3. Ask the AI to review

```text
Review my latest diff against AI_DEV.md section 5 red lines.
List violations and fixes only (do not rewrite unrelated files).
```

---

## 4. Commit message help

```text
From the current diff, write a 1–2 sentence English commit message
focused on why (e.g. map living-room light so the panel can drive Modbus).
```
