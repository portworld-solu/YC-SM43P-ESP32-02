#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APDS9930_I2C_ADDR 0x39

esp_err_t apds9930_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit);
esp_err_t apds9930_read(float *lux, uint16_t *ch0, uint16_t *ch1, uint16_t *ps);
uint8_t apds9930_id(void);
void apds9930_deinit(void);

#ifdef __cplusplus
}
#endif
