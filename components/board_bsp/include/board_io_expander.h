#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "esp_io_expander.h"
#include "driver/i2c_master.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * NCA9555 / TCA9555 pin map (matched to schematic net names)
 *
 * Port 0:
 *   P0.0 LCD_CS
 *   P0.1 TP_RST
 *   P0.2 LCD_RST_L
 *   P0.3 LCD_SDA
 *   P0.4 LCD_SCL
 *   P0.5 CH390D_INT (input; 新板 CS/INT 对调后 INT 在扩展器)
 *   P0.6 RTCIC_INT_L (input, active low)
 *   P0.7 CH390D_RST
 *   （CH390 CS 已改 MCU GPIO6，见 BOARD_ETH_CH390_SPI_CS_PIN；原 INT 脚）
 *
 * Port 1 (YC-S3-02 v1.1):
 *   P1.0 GPIO_OUT      — RS485 DE
 *   P1.1 BEEP          — buzzer (active high). Backlight is MCU GPIO4 LEDC.
 *   P1.2 GPIO_SW       — GT4157 UART mux (1=Zigbee/NC, 0=RS485/NO; transistor-inverted to SW_S)
 *   P1.3 RF_PWREN_H    — Zigbee module power enable
 *   P1.4 ZY_RST        — Zigbee reset (active low)
 *   P1.5 ZY_PA00       — Zigbee sideband GPIO
 *   P1.6 Light_INT     — ALS interrupt (input)
 *   P1.7 TP16          — spare / test point
 */
#define BOARD_IO_EXP_LCD_CS         IO_EXPANDER_PIN_NUM_0
#define BOARD_IO_EXP_TP_RST         IO_EXPANDER_PIN_NUM_1
#define BOARD_IO_EXP_LCD_RST        IO_EXPANDER_PIN_NUM_2
#define BOARD_IO_EXP_LCD_SDA        IO_EXPANDER_PIN_NUM_3
#define BOARD_IO_EXP_LCD_SCL        IO_EXPANDER_PIN_NUM_4
/** 新板：P0.5 = CH390 INT（输入）。旧名 CS 保留为别名以免漏改编译失败。 */
#define BOARD_IO_EXP_CH390_INT      IO_EXPANDER_PIN_NUM_5
#define BOARD_IO_EXP_CH390_CS       BOARD_IO_EXP_CH390_INT /* deprecated alias */
#define BOARD_IO_EXP_RTC_INT        IO_EXPANDER_PIN_NUM_6
#define BOARD_IO_EXP_CH390_RST      IO_EXPANDER_PIN_NUM_7
#define BOARD_IO_EXP_GPIO_OUT       IO_EXPANDER_PIN_NUM_8
#define BOARD_IO_EXP_LCD_PWM        IO_EXPANDER_PIN_NUM_9  /* schematic net; now used as BEEP */
#define BOARD_IO_EXP_BEEP           BOARD_IO_EXP_LCD_PWM
#define BOARD_IO_EXP_GPIO_SW        IO_EXPANDER_PIN_NUM_10
#define BOARD_IO_EXP_RF_PWREN       IO_EXPANDER_PIN_NUM_11
#define BOARD_IO_EXP_ZY_RST         IO_EXPANDER_PIN_NUM_12
#define BOARD_IO_EXP_ZY_PA00        IO_EXPANDER_PIN_NUM_13
#define BOARD_IO_EXP_LIGHT_INT      IO_EXPANDER_PIN_NUM_14
#define BOARD_IO_EXP_TP16           IO_EXPANDER_PIN_NUM_15

typedef enum {
    BOARD_UART_MUX_RS485 = 0, /**< GT4157 NO path → FPC20 UART / RS485 */
    BOARD_UART_MUX_ZIGBEE = 1, /**< GT4157 NC path → ZYZBP008 */
} board_uart_mux_mode_t;

/** Build pin mask from menuconfig pin index (0–15). */
#define BOARD_IO_EXP_PIN_IDX(n)     ((esp_io_expander_pin_num_t)(1ULL << (n)))

/**
 * @brief Init expander on TP_SCL/TP_SDA I2C bus (idempotent).
 * @param i2c_bus Shared bus handle, or NULL to create one on GPIO7/15.
 */
esp_err_t board_io_expander_init(i2c_master_bus_handle_t i2c_bus);

/**
 * @brief I2C bus owned/created by expander init(NULL), or NULL if display owns the bus.
 * Display init should adopt this when eth/other opened I2C1 first.
 */
i2c_master_bus_handle_t board_io_expander_get_i2c_bus(void);

esp_io_expander_handle_t board_io_expander_get(void);

/** LCD_RST_L only (NCA9555 P0.2): assert low then release. */
esp_err_t board_io_expander_lcd_reset_pulse(void);

/**
 * Drive LCD CS/SCL/SDA (P0.0/P0.4/P0.3) to a known pattern and read the pad
 * level back via the input register. Verifies the NCA9555 outputs physically
 * reach the ST7701. Returns ESP_OK only if every line matches the driven level.
 */
esp_err_t board_io_expander_spi_lines_selftest(void);

/** LCD_RST_L + TP_RST: assert low then release (before ST7701 / GT911). */
esp_err_t board_io_expander_lcd_reset_sequence(void);

/** Touch reset only (GT911) — optional extra pulse after LCD sequence. */
esp_err_t board_io_expander_touch_reset_pulse(void);

/** CH390D RST: low then high. */
esp_err_t board_io_expander_ch390_reset_pulse(void);

/**
 * Legacy：扩展器片选（旧板 CS=P0.5）。新板 CS 在 MCU GPIO，此函数返回 NOT_SUPPORTED。
 */
esp_err_t board_io_expander_ch390_cs_set(bool selected);

/** 读 CH390 INT（P0.5），1=高 / 0=低。 */
esp_err_t board_io_expander_ch390_int_get(int *level_out);

/**
 * Legacy expander-software-PWM backlight (only if BOARD_BACKLIGHT_VIA_IO_EXPANDER).
 * New boards use MCU GPIO LEDC via board_backlight_set().
 */
esp_err_t board_io_expander_backlight_set(int brightness_percent);

/** Map arbitrary percent to nearest stable PWM band (same as backlight_set uses). */
int board_io_expander_backlight_quantize(int brightness_percent);

/** Port1 GPIO_OUT / misc output (index from Kconfig). */
esp_err_t board_io_expander_gpio_out_set(bool high);

/** Beep on expander pin (default P1.1) when CONFIG_BOARD_BEEP_VIA_IO_EXPANDER. */
esp_err_t board_io_expander_beep_set(int on);

/**
 * RTC interrupt line (RTCIC_INT_L): returns true when IRQ asserted (pin low).
 */
bool board_io_expander_rtc_int_active(void);

/**
 * UART0 mux (Zigbee ↔ RS485). Mutually exclusive on YC-S3-02.
 * Default / power-on is RS485 (GPIO_SW low → SW_S high → NO).
 */
esp_err_t board_io_expander_uart_mux_set(board_uart_mux_mode_t mode);
board_uart_mux_mode_t board_io_expander_uart_mux_get(void);

/** Zigbee RF power (RF_PWREN_H). */
esp_err_t board_io_expander_zigbee_power(bool on);

/** Pulse ZY_RST low then release. */
esp_err_t board_io_expander_zigbee_reset_pulse(void);

/** Optional ZY_PA00 level (P1.5). Keep HIGH for normal app boot. */
esp_err_t board_io_expander_zigbee_pa00_set(bool high);

/**
 * Full ZYZBP008 bring-up: mux→Zigbee, RF power on, PA00=1, nRST pulse, settle.
 * Call before opening UART / sending 0xFE frames.
 */
esp_err_t board_io_expander_zigbee_boot(bool pulse_reset);

/** Log GPIO_SW / RF_PWREN / ZY_RST / ZY_PA00 pad levels (for UART link debug). */
esp_err_t board_io_expander_zigbee_diag_log(void);

/** Light sensor INT (Light_INT): true when pin reads high. */
bool board_io_expander_light_int_high(void);

/**
 * Exclusive use of the shared TP I2C bus (nested).
 * While held, UI must not drive GT911 — call from ALS/expander helpers.
 */
void board_tp_i2c_exclusive_acquire(void);
void board_tp_i2c_exclusive_release(void);
bool board_tp_i2c_exclusive_held(void);

/**
 * App-level lock for secondary TP-I2C users (RTC / expander / ALS).
 * Does not replace the IDF bus mutex; prevents overlapping long ops.
 * @return true if lock taken within timeout_ms.
 */
bool board_tp_i2c_lock(uint32_t timeout_ms);
void board_tp_i2c_unlock(void);

#ifdef __cplusplus
}
#endif
