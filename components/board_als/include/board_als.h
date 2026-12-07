#pragma once

/**
 * @file board_als.h
 * Ambient light / proximity (YC-S3-02 Light FPC on TP I2C).
 * INT → NCA9555 P1.6. IR blink/proximity for chips that expose an IR LED/PS.
 */

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BOARD_ALS_LUX_LEVELS 7

typedef enum {
    BOARD_ALS_CHIP_NONE = 0,
    BOARD_ALS_CHIP_LTR303,
    BOARD_ALS_CHIP_LTR553, /**< ALS + IR proximity */
    BOARD_ALS_CHIP_RPR0521, /**< ALS + IR proximity @0x38 */
    BOARD_ALS_CHIP_EM30918, /**< Epticore EM30918/EM3071x ALS+PS @0x24 */
    BOARD_ALS_CHIP_STK3311, /**< ALS+PS; 7-bit addr often 0x24 on this board */
    BOARD_ALS_CHIP_APDS9930, /**< ALS + IR proximity @0x39 */
    BOARD_ALS_CHIP_BH1750,
    BOARD_ALS_CHIP_INT_ONLY, /**< Light_INT digital pad only */
} board_als_chip_t;

typedef struct {
    bool ready;
    board_als_chip_t chip;
    uint8_t addr_7bit;
    uint8_t part_id;
    char part[24];
    float lux;
    uint8_t lux_level; /**< 1..7 */
    char lux_bar[16];
    float ir_ratio;    /**< CH1/(CH0+CH1); -1 if no IR channel */
    float ir_dist_cm;  /**< IR proximity estimate cm; -1 if invalid */
    uint16_t ch0;
    uint16_t ch1;
    uint16_t ps;       /**< proximity count; 0 if N/A */
    bool int_high;
    bool adc_ok;
} board_als_sample_t;

typedef struct {
    uint8_t known[8];
    uint8_t known_n;
    uint8_t extra[8];
    uint8_t extra_n;
    uint8_t addrs[8];
    uint8_t count;
    uint8_t port1; /**< NCA9555 P1 input; bit6 = Light_INT */
    bool int_high;
    char summary[160];
} board_als_scan_t;

esp_err_t board_als_init(void);
bool board_als_ready(void);
board_als_chip_t board_als_chip(void);
uint8_t board_als_addr(void);
uint8_t board_als_part_id(void);

esp_err_t board_als_scan_bus(board_als_scan_t *out);
esp_err_t board_als_probe(void);
esp_err_t board_als_read(board_als_sample_t *out);

bool board_als_int_high(void);
esp_err_t board_als_int_toggle_test(uint32_t sample_ms, int *flips_out);

esp_err_t board_als_proximity_arm(bool enable);
esp_err_t board_als_ir_blink(int pulses);
esp_err_t board_als_ir_flash_visible(uint32_t duration_ms);

uint8_t board_als_lux_to_level(float lux, char *bar, size_t bar_len);
float board_als_estimate_ir_dist_cm(float ir_ratio, uint16_t ch1);
float board_als_estimate_ir_dist_from_ps(uint16_t ps);

#ifdef __cplusplus
}
#endif
