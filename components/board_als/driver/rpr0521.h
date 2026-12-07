#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RPR0521_I2C_ADDR 0x38

esp_err_t rpr0521_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit);
esp_err_t rpr0521_read(float *lux, uint16_t *als0, uint16_t *als1, uint16_t *ps);
void rpr0521_deinit(void);

#ifdef __cplusplus
}
#endif
