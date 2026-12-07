#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BH1750_ADDR_L 0x23
#define BH1750_ADDR_H 0x5C

esp_err_t bh1750_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit);
esp_err_t bh1750_read_lux(float *lux);
void bh1750_deinit(void);

#ifdef __cplusplus
}
#endif
