# 5-1、Temperature / humidity calibration

> Status: skeleton

---

## 1. Prepare

1. Notes 1–2 done; home shows T/H (not `--`)  
2. Reference meter; stabilize in the same environment TODO e.g. 10–15 min  
3. Editable file: `main/board/aht20_calib.h`  

---

## 2. Open the tool / page

1. Open `customer_sdk/main/board/aht20_calib.h`  
[Screenshot]

2. Find OFFSET / SCALE macros (use real names in the file)  
[Screenshot]

---

## 3. Detailed steps

1. Record panel vs reference and compute offset  
   - Example: panel 26.0°C, reference 25.0°C → panel high by 1.0  

2. Edit calibration macros only in this open-layer file  
[Screenshot: before / after]

3. Save → rebuild → flash app image (storage usually unchanged)  

4. RESET and compare again  
[Screenshot]

5. Success criteria: error within acceptance (TODO e.g. ±0.5°C)  

**Do not** apply the same OFFSET again inside the theme UI.

---

## 4. Troubleshooting

### 1. No change after edit

- Confirm new firmware was flashed  
- Confirm the edited header is the one compiled  

### 2. Non-linear error

- Simple OFFSET/SCALE may be insufficient — escalate to vendor  

### 3. Still `--`

- Fix sensing first (note 2), then calibrate  

---

## (Optional) Related repo docs

- `docs/THEME_SECONDARY_DEV_EN.md` § AHT20
- `main/board/aht20_calib.h`
