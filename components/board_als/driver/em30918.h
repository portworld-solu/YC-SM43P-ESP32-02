#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Epticore EM30918 / EM3071x 族：7bit 常见 0x24（手册偶写 0x48=写地址）。 */
#define EM30918_I2C_ADDR 0x24

esp_err_t em30918_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit);
esp_err_t em30918_read(float *lux, uint16_t *als, uint16_t *ir_unused, uint16_t *ps);
uint8_t em30918_pid(void);
bool em30918_ready(void);
/** 接近测：确保 PS+IR LED 使能；disable 时保留 ALS。 */
esp_err_t em30918_proximity_arm(bool enable);
void em30918_deinit(void);

#ifdef __cplusplus
}
#endif
