# YC-S3-02 / YC-SM43P — board pins & panel

Software defaults: `config/sdkconfig.board.395hsd.defaults`  
Expander bit map: `components/board_bsp/include/board_io_expander.h`  
RGB / touch bring-up: `components/board_bsp/src/withthewind_board_lvgl_init.c`  
Adapt notes (Zigbee / ALS / IR / CH390 CS·INT swap): [BOARD_YC_S3_02_ADAPT.md](./BOARD_YC_S3_02_ADAPT.md)

## Schematics

YC-S3-02 原理图（本仓）：

| Figure | File |
|--------|------|
| ESP32-S3 MCU | [images/mcu_esp32s3_s3_02.png](images/mcu_esp32s3_s3_02.png) |
| NCA9555 expander | [images/nca9555_expander_s3_02.png](images/nca9555_expander_s3_02.png) |
| Light / proximity FPC (J6) | [images/light_sensor_fpc.png](images/light_sensor_fpc.png) |
| ZYZBP008 Zigbee | [images/zigbee_zyzbp008.png](images/zigbee_zyzbp008.png) |
| LCD RGB565 connector | [images/lcd_rgb565_connector.png](images/lcd_rgb565_connector.png) |
| UART / GPIO header | [images/uart_gpio_connector.png](images/uart_gpio_connector.png) |

![MCU YC-S3-02](images/mcu_esp32s3_s3_02.png)

![NCA9555 YC-S3-02](images/nca9555_expander_s3_02.png)

![Light sensor FPC](images/light_sensor_fpc.png)

![ZYZBP008](images/zigbee_zyzbp008.png)

![LCD connector](images/lcd_rgb565_connector.png)

![UART GPIO](images/uart_gpio_connector.png)

## Display (firmware)

| Item | Value |
|------|-------|
| Panel | ST7701S RGB parallel |
| Color | RGB565 |
| Resolution | 480 × 480 |
| Touch | GT911 (I2C) |
| TP I2C SCL / SDA | **GPIO7 / GPIO15** (shared with NCA9555 / ALS / RTC) |
| Backlight | MCU **GPIO4** LEDC PWM |
| Framebuffers | 3 FB + avoid_tear + bounce_h=40 |

## RGB data / sync (MCU GPIO — firmware)

| Signal | GPIO | Notes |
|--------|------|-------|
| DATA0–4 (B) | 5, 45, 48, 47, 21 | LSB = DATA0 |
| DATA5–10 (G) | 14, 13, 12, 11, 10, 9 | |
| DATA11–15 (R) | 46, 3, 8, 18, 17 | |
| VSYNC | 39 | |
| HSYNC | 38 | |
| DE | 40 | |
| PCLK | 41 | |
| DISP | -1 | unused |

## NCA9555 (I2C 0x20) — YC-S3-02 v1.1

**Port 0**

| Bit | Net | Role |
|-----|-----|------|
| P0.0 | LCD_CS | Panel 3-wire SPI CS |
| P0.1 | TP_RST | Touch reset |
| P0.2 | LCD_RST_L | Panel reset |
| P0.3 | LCD_SDA | 3-wire SPI data |
| P0.4 | LCD_SCL | 3-wire SPI clock |
| P0.5 | CH390D_INT | Ethernet INT (**input**, polled) |
| P0.6 | RTCIC_INT_L | RTC interrupt (input, active low) |
| P0.7 | CH390D_RST | Ethernet reset |

**Port 1**

| Bit | Net | Role |
|-----|-----|------|
| P1.0 | GPIO_OUT | RS485 DE |
| P1.1 | BEEP | Buzzer (active high) |
| P1.2 | GPIO_SW | UART mux: 0=RS485, 1=Zigbee |
| P1.3 | RF_PWREN_H | Zigbee module power |
| P1.4 | ZY_RST | Zigbee reset (active low) |
| P1.5 | ZY_PA00 | Zigbee sideband GPIO |
| P1.6 | Light_INT | ALS interrupt (input) |
| P1.7 | TP16 | spare |

## CH390 Ethernet (SPI) — CS/INT swapped vs older SM43P

| Signal | Connection |
|--------|------------|
| SPI host | SPI3 |
| MISO / MOSI / SCLK | GPIO1 / GPIO2 / GPIO42 |
| CS | MCU **GPIO6** (soft CS) |
| RST | NCA9555 P0.7 |
| INT | NCA9555 **P0.5** (driver polls; no MCU ISR) |
| SPI clock | 4 MHz recommended |

## UART0 mux (RS485 ↔ Zigbee)

| Item | Value |
|------|-------|
| UART | UART0 TX/RX = GPIO43 / GPIO44 |
| Switch | GT4157 via `GPIO_SW` (P1.2) |
| Module | **ZYZBP008-GW07** |
| nRST | NCA9555 P1.4 (`ZY_RST`, 100 Ω) |
| PA00 | NCA9555 P1.5 (`ZY_PA00`) |
| RF power | NCA9555 P1.3 (`RF_PWREN_H`) |
| API | `board_uart_mux.h` / `board_zigbee.h` |
| Default | RS485 (Zigbee RF off) |

模拟开关（客户操作：[HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md)）：

![GT4157 UART0 mux](images/uart0_gt4157_mux.png)

| GPIO_SW P1.2 | SW_S | COM 接到 | 功能 |
|--------------|------|----------|------|
| 0（默认） | 1 | **NO** `UART_*_NO` | RS485 |
| 1 | 0 | **NC** `UART_*_NC` | Zigbee |

ZYZBP008 模组：[images/zigbee_zyzbp008.png](images/zigbee_zyzbp008.png)。UART0 与 RS485 **互斥**。

## ALS / IR proximity

| Item | Value |
|------|-------|
| Connector | J6 Light sensor FPC6P |
| Bus | TP I2C SCL/SDA = **GPIO7 / GPIO15**（与 GT911 / NCA9555 同总线） |
| INT | J6 pin3 → `Light_INT` → NCA9555 **P1.6** |
| VCC | MCU_VDD 3.3 V |
| API | `board_als.h` (`board_als_read` / `board_als_ir_blink` / …) |

Schematic: [images/light_sensor_fpc.png](images/light_sensor_fpc.png).

## How to change pins

1. Edit `config/sdkconfig.board.395hsd.defaults`, then `idf.py fullclean` + `reconfigure`.
2. Or `idf.py menuconfig` → **Board: RGB LCD** / **CH390** / **NCA9555** / **ALS** / **Zigbee**.
3. Expander macros: `board_io_expander.h`, then full rebuild.
