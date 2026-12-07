# 1、Flash programming method (direct programming)

> Status: body already exists in Youdao · this file is a repo checklist  
> Fill flash addresses from your real partition table / CSV.

---

## 1. Prepare files

1. `bootloader.bin` — guide / bootloader  
2. `partition-table.bin` — partition table  
3. `ota_data_initial.bin` — OTA data init  
4. `lvgl_demo_v8.bin` — main app (TODO: rename if your package differs)  
5. `storage.bin` — SPIFFS image (**required; missing icons if skipped**)  

(Optional) address table — fill then remove TODO:

| File | Flash address | Notes |
|------|---------------|-------|
| bootloader.bin | TODO e.g. `0x0` | |
| partition-table.bin | TODO e.g. `0x8000` | |
| ota_data_initial.bin | TODO | |
| app .bin | TODO e.g. `0x10000` | |
| storage.bin | TODO | SPIFFS |

---

## 2. Open the flash tool

1. Click ChipType and select `ESP32-S3`  
[Screenshot]

2. Click to enter the programming page  
[Screenshot]

---

## 3. Detailed steps

1. Select the files to program  
[Screenshot]

2. Enter each file’s flash address and enable the file  
[Screenshot]

3. Select programming parameters  
[Screenshot]  
   1. Check SPI speed (default)  
   2. Check DIO mode (default)  
   3. Check DoNotChgBin (default)  
   4. Connect the board via Type-C and select the COM port  
   5. Select the programming baud rate  

4. Click erase and wait until erase succeeds  
[Screenshot]

5. Click start and wait while programming runs  
[Screenshot]

6. Programming completed  
[Screenshot]

7. Press the RESET button and check the final result on screen  
[Screenshot]

---

## 4. Troubleshooting

### 1. Failure case 1

- Address may be wrong  
[Screenshot]  
- Or the CSV partition table does not match the files  
[Screenshot]

### 2. Failure case 2

- Serial port connection failed  
[Screenshot]  
- Method 1: hold BOOT, then click start  
- Method 2: hold BOOT, short-press RESET, release BOOT, then click start  

### 3. Failure case 3

- Wrong parameter settings  
[Screenshot]  
- Baud rate too high can fail mid-way — lower it  
- With DoNotChgBin checked, SPI config inside the bin is not modified  

---

## (Optional) Related repo docs

- `docs/api_guide/en/02_build.md`
- `docs/THEME_SECONDARY_DEV_EN.md`
