#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define LTR303_I2C_ADDR_DEFAULT 0x29
#define LTR553_I2C_ADDR         0x23

esp_err_t ltr303_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit, uint8_t *part_id_out);
esp_err_t ltr303_read_lux(float *lux, uint16_t *ch0, uint16_t *ch1, float *ir_ratio);
esp_err_t ltr303_read_ps(uint16_t *ps);
bool ltr303_has_ps(void);
void ltr303_deinit(void);

#ifdef __cplusplus
}
#endif
