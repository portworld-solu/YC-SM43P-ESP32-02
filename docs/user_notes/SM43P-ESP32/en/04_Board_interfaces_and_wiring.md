# 4、Board interfaces and wiring

> Status: skeleton · capability cards + wiring; do not publish full private pin maps

---

## 1. Prepare

1. Board, Type-C cable, optional RS485 device, optional Ethernet cable  
2. Multimeter / screwdriver as needed  
3. Notes 1–2 done; board runs standalone  

---

## 2. Open the tool / page

1. Place the board face-up and match silkscreen labels  
[Screenshot: front annotated]

2. Flip to terminal side if present  
[Screenshot: terminals annotated]

---

## 3. Detailed steps

### 1. Power and debug port

1. Connect Type-C to PC or PSU  
[Screenshot]  
2. Same port is used as the flash COM port  
3. Success criteria: COM appears; screen can light  

### 2. BOOT / RESET keys

1. Point out BOOT and RESET  
[Screenshot]  
2. Review download-mode key sequence from note 1 troubleshooting  

### 3. Display & touch (on-board)

1. Note size/resolution (e.g. 4″ / 480×480 — edit to match)  
2. Customers normally **do not** remux display pins; see note 2 if abnormal  

### 4. RS485

1. Point out A / B / GND (or terminal numbers)  
[Screenshot]  
2. Wire panel A→device A, B→B, common GND  
3. Default software side often UART0 · TX43/RX44 · 115200 (confirm delivery notes)  
4. If console owns UART0, resolve conflict per secondary-dev docs  

### 5. Ethernet (if RJ45 / PoE)

1. Plug cable  
[Screenshot]  
2. TODO: LED meaning; PoE support  

### 6. AHT20 (if fitted)

1. Point to module / connector  
[Screenshot]  
2. Shares I2C with touch; calibrate in `5-1`  

### 7. Do not remux yourself

1. Backlight GPIO and full expander nets live in board BSP  
2. New pinout needs a vendor BSP rebuild  

Success criteria: reader can wire Type-C and RS485 and knows what not to remux.

---

## 4. Troubleshooting

### 1. RS485 no response

- Check A/B swap, GND, baud, slave ID, termination  
- See note 7  

### 2. Ethernet link down

- Swap cable / port; confirm firmware enables ETH  

### 3. Want to change backlight GPIO

- Public API is brightness % only; remux needs vendor  

---

## (Optional) Related repo docs

- `docs/THEME_SECONDARY_DEV_EN.md` § hardware
- `docs/api_guide/en/10_gpio_rs485.md`
