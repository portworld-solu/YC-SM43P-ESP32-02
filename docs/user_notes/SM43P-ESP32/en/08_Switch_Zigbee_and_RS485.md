# 8、Switch Zigbee and RS485

> Status: follow-along · UART0 is exclusive; default is RS485

Full circuit and API: [docs/HOWTO_SWITCH_RS485_ZIGBEE.md](../../../HOWTO_SWITCH_RS485_ZIGBEE.md)

---

## 1. Prepare

1. Board: **YC-S3-02** (repo `SM-43P-ESP32-S3-02`), not first-gen YC-SM43P  
2. Notes 1 and 2 done: firmware flashed, UI responds  
3. Decide **RS485** or **Zigbee** for this session (they cannot share UART0)  
4. Headers: `board_uart_mux.h`, `board_zigbee.h`  

---

## 2. Open the tool / page

1. Hardware: two GT4157 switches + Q2  
![GT4157 mux](../../../images/uart0_gt4157_mux.png)

2. Software default: `main/main.c` calls `board_uart0_claim_rs485()` at boot  
3. Switch API: `components/board_zigbee/include/board_uart_mux.h`

---

## 3. Detailed steps

### 1. See which path is active

1. Serial log: `UART0 route → RS485` or `UART0 route → Zigbee`  
2. Or call `board_uart0_is_zigbee()`  
3. Success: you can say which path is live  

### 2. Use RS485 (default)

1. Keep factory default, or call `board_uart0_claim_rs485()`  
2. Wire A/B as in note 7  
3. Success: on-screen switches drive the slave  

### 3. Switch to Zigbee

1. Stop RS485 polling / writes  
2. Call:

```c
board_uart0_claim_zigbee();
```

3. Wait for log `UART0 mux → Zigbee` (RF power on + ZYZBP008 reset)  
4. UART0 is now for the Zigbee host only  
5. Success: log shows Zigbee; RS485 slaves stop following the panel  

### 4. Switch back to RS485

1. Call `board_uart0_claim_rs485()`  
2. Success: log `UART0 mux → RS485`; note-7 slaves work again  

### 5. Probe the module only (then restore RS485)

```c
board_zigbee_probe_result_t zb;
board_zigbee_probe(&zb, false);
```

Success: inspect `zb.at_ok` / `zb.hint`, route returns to RS485.

---

## 4. Troubleshooting

### 1. Lights stop after switching to Zigbee

- Symptom: RS485 loads ignore the panel  
- Cause: UART0 given to Zigbee; RS485 suspended  
- Fix 1: `board_uart0_claim_rs485()`  
- Fix 2: reboot (default is still RS485)  

### 2. `claim_zigbee` fails

- Symptom: `ESP_ERR_NOT_SUPPORTED`  
- Cause: `CONFIG_APP_ENABLE_ZIGBEE` off, or expander not ready  
- Fix 1: keep it `y` in `sdkconfig.board.yc_s3_02.defaults`  
- Fix 2: switch only after display / NCA9555 init  

### 3. Need Zigbee from power-on

- Symptom: every boot is RS485  
- Cause: `main.c` defaults to `claim_rs485`  
- Fix 1: change that call to `board_uart0_claim_zigbee()` and reflash  
- Fix 2: use the separate Zigbee-gateway product tree for a full gateway UI  

---

## Related docs

- `docs/HOWTO_SWITCH_RS485_ZIGBEE.md`
- `docs/BOARD_PINOUT.md`
- `docs/images/uart0_gt4157_mux.png`
