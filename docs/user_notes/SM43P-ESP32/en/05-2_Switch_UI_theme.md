# 5-2、Switch UI theme

> Status: skeleton

---

## 1. Prepare

1. Project builds; target `esp32s3`  
2. File: `main/app_ui_theme_select.h`  
3. Theme IDs: one of the Hub themes (often default `SLATE`)  
4. Theme sources: `ui/themes/<name>/`  

---

## 2. Open the tool / page

1. Open `main/app_ui_theme_select.h`  
[Screenshot]

2. (Optional) browse `ui/themes/` to confirm the folder exists  
[Screenshot]

---

## 3. Detailed steps

1. Set `APP_UI_THEME_ID` to the target ID (use enum names in the header)  
[Screenshot: before / after]

2. Run `idf.py reconfigure` (or your published equivalent)  

3. Rebuild and flash per note 1  

4. If icons differ: decide whether to reflash `storage.bin`  

5. RESET and confirm home style changed  
[Screenshot: before / after]

6. Success criteria: colors / layout match the target theme  

---

## 4. Troubleshooting

### 1. Still old theme

- Method 1: reconfigure then rebuild  
- Method 2: fullclean  

### 2. Build cannot find theme

- Check valid IDs and `ui/themes/` membership  

### 3. Only need one label change

- See note 6; edit current theme files only  

---

## (Optional) Related repo docs

- `docs/api_guide/en/15_hub.md`
- `docs/THEME_SECONDARY_DEV_EN.md`
