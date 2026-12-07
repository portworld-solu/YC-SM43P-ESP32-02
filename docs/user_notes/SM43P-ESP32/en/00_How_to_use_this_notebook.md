# 0、How to use this notebook

Field SOP for **YC-S3-02**. Repo doc index: [docs/README.md](../../../README.md).

---

## 1. Prepare

1. Product model: YC-S3-02 / SM-43P-ESP32-S3-02  
2. Materials: board, Type-C cable, flash tool, firmware package  
3. Language: Chinese and English notes are paired; step numbers must match  

---

## 2. Open the tool / page

1. Open `docs/user_notes/SM43P-ESP32/en/` in this repo  
2. Open notes in order (do not skip)  
[Screenshot]

---

## 3. Detailed steps (reading order)

1. Read `1、Flash programming method (direct programming)` and flash the firmware  
2. Read `2、How to verify flashing` — icons, touch, humidity/temperature  
3. For on-screen features: `3、Device features`  
4. For connectors / wiring: `4、Board interfaces and wiring`  
5. For parameters: `5、How to change parameters`, then `5-1` / `5-2` as needed  
6. For UI skinning: `6、How to change the UI`  
7. For RS485 field control: `7、Control devices over RS485`  
8. To switch UART0 between RS485 and Zigbee: `8、Switch Zigbee and RS485`  
9. For API / paths: appendix `A、API and path cheat sheet`  

Success criteria: the reader knows which note to open next.

---

## 4. Troubleshooting

### 1. Missing note

- Symptom: a numbered note is absent  
- Method 1: check [docs/README.md](../../../README.md) and this folder’s README  
- Method 2: look up the same number in the Chinese/English pair  

### 2. CN/EN step mismatch

- Symptom: Chinese has 7 steps, English has 5  
- Cause: steps added/removed during translation  
- Method 1: treat the Chinese outline as master and align English  

### 3. Need deeper source changes

- Method 1: read `docs/THEME_SECONDARY_DEV_EN.md`  
- Method 2: read `docs/api_guide/en/00_secondary_dev.md`  

---

## (Optional) Related repo docs

- `docs/user_notes/SM43P-ESP32/README.md`
- `docs/THEME_SECONDARY_DEV_EN.md`
