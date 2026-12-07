# 6、How to change the UI

> Status: skeleton · UI / theme only; no blocking bus I/O in this note

---

## 1. Prepare

1. Build/flash works; note 2 confirms current theme  
2. Decide scope: colors / copy / icons / layout / click semantics  
3. Allowed: `ui/themes/<current>/`, `spiffs_image/`, other open layers  
4. Forbidden: long `app_modbus_*` / network inside LVGL callbacks; use `notify_widget` for bus  

---

## 2. Open the tool / page

1. Confirm current theme ID (see `5-2`)  
2. Open `ui/themes/<name>/`  
[Screenshot: tree]  
3. Typical files (names may vary):  
   - `palette.c` — colors  
   - `theme_local.c` / `pages_*.c` / `home.c` — pages & strings  
   - icons: `spiffs_image/icons/...`  

---

## 3. Detailed steps

### 1. Colors

1. Edit `palette.c` (or equivalent)  
[Screenshot]  
2. Rebuild, flash, RESET  

### 2. Copy / labels

1. Locate strings on home / settings  
[Screenshot]  
2. Edit text (watch truncation for long translations)  
3. Rebuild and verify  

### 3. Icons

1. Replace PNGs under `spiffs_image/icons/` (keep size/name compatible)  
[Screenshot]  
2. Rebuild and flash `storage.bin` (note 1)  
3. Success criteria: new icons, no blanks  

### 4. Click semantics (UI layer)

1. In theme callbacks: `hub_model_*` then `hub_ui_refresh()`  
2. Field devices: enqueue only — see note 7; **do not** block on UART in LVGL  

### 5. Success criteria

- Target look / copy correct  
- Touch remains smooth  
- State stays consistent via `hub_model` (not label-only hacks)  

---

## 4. Troubleshooting

### 1. No visible change

- Confirm you edited the **active** theme folder  
- Confirm new firmware flashed  

### 2. Old icons remain

- Reflash `storage.bin`  

### 3. Tap freezes UI

- Move bus I/O out of LVGL callbacks (note 7)  

### 4. Cloud and panel disagree

- Stop label-only updates; use model + refresh  

---

## (Optional) Related repo docs

- `docs/api_guide/en/15_hub.md`
- `docs/api_guide/en/16_icons.md`
- `docs/api_guide/en/14_gui_task.md`
