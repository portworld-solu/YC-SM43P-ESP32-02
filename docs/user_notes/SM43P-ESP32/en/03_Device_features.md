# 3、Device features

> Status: skeleton · describe what the user sees on screen, not code layers

---

## 1. Prepare

1. Notes 1–2 done; display and touch work  
2. Finger ready; optional phone on same network if documenting Wi‑Fi / cloud  

---

## 2. Open the tool / page

1. Power on to the default theme home  
[Screenshot: full home]

2. Open settings / rooms / scenes (label real entry points for your theme)  
[Screenshot]

---

## 3. Detailed steps (feature walkthrough)

### 1. Home overview

1. Point out rooms, scenes, T/H, network status areas  
[Screenshot]  
2. TODO: list card names for the shipped theme  

### 2. Room / device switches

1. Tap a switch  
[Screenshot]  
2. Observe state change (on/off, color, toast)  
3. Success criteria: UI matches expectation  

### 3. One-tap scenes

1. Open scenes / tap a scene (away / home, etc.)  
[Screenshot]  
2. Observe linked widgets updating  

### 4. Temperature & humidity (if AHT20 fitted)

1. Find T/H on home  
[Screenshot]  
2. Read-only sensing; calibration in `5-1`  

### 5. Backlight / beep (if UI exposes them)

1. TODO: brightness steps  
[Screenshot]  
2. TODO: whether click beep can be muted  

### 6. Wi‑Fi / cloud (shipped / optional)

1. TODO: where provisioning starts  
[Screenshot]  
2. TODO: how success is shown  
3. If not shipped: state “not in this delivery / needs secondary development”  

### 7. BLE near-field (optional)

1. TODO: supported or not; pairing steps  
[Screenshot]

### 8. RS485 field control (optional)

1. Factory image may not drive field devices yet — see note 7  
2. Do not expand wiring / registers here  

Success criteria: reader can point to each major on-screen area and say what it does.

---

## 4. Troubleshooting

### 1. UI changes but field device does not

- Cause: no bus bridge / not wired  
- Method 1: confirm RS485 is in scope  
- Method 2: see note 7  

### 2. Large T/H offset vs reference meter

- See `5-1`  

### 3. Empty submenu

- Method 1: confirm `storage.bin` flashed  
- Method 2: see note 6  

---

## (Optional) Related repo docs

- `docs/THEME_SECONDARY_DEV_EN.md`
- `docs/api_guide/en/19_control_map.md`
