# 2、How to verify flashing

> Status: skeleton · follows note 1

---

## 1. Prepare

1. Note 1 finished; tool shows success  
2. Board RESET already pressed  
3. Ready to check screen, touch, optional serial log  

---

## 2. Open the tool / page

1. Look at the panel screen (flash tool not required)  
[Screenshot: normal home]

2. (Optional) open a serial terminal on the same COM, baud TODO e.g. `115200`  
[Screenshot]

---

## 3. Detailed steps

1. Confirm the display lights up with the theme home (not black / corrupted)  
[Screenshot]

2. Confirm icons are not empty boxes  
[Screenshot: good vs bad]

3. Tap a home switch / button and confirm touch responds  
[Screenshot]

4. If AHT20 is fitted: temperature / humidity must not stay `--`  
[Screenshot]

5. Success criteria: icons OK + touch OK + (if fitted) live T/H values  

---

## 4. Troubleshooting

### 1. UI present but icons empty

- Cause: `storage.bin` not flashed / wrong SPIFFS address  
- Method 1: flash `storage.bin` per note 1, then RESET  
- Method 2: recheck partition CSV addresses  
[Screenshot]

### 2. Black screen

- Method 1: erase and full reflash per note 1  
- Method 2: confirm ChipType is `ESP32-S3`  

### 3. No touch

- Method 1: RESET again  
- Method 2: retry power via another Type-C cable  
[Screenshot]

### 4. T/H always `--`

- See note `5-1` and module presence / enable flags  

---

## (Optional) Related repo docs

- `docs/THEME_SECONDARY_DEV_EN.md` FAQ
- `docs/api_guide/en/16_icons.md`
