#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Init AHT20 on the shared TP_SCL/TP_SDA bus (idempotent). */
esp_err_t aht20_init(i2c_master_bus_handle_t bus);

/**
 * Trigger one measurement and fill temperature (°C) and relative humidity (%RH)
 * after customer calibration macros in board/aht20_calib.h.
 * Either output pointer may be NULL if that value is not needed.
 */
esp_err_t aht20_read(float *temp_c, float *rh_pct);

/**
 * Same measurement as aht20_read(), but without applying aht20_calib.h macros.
 * Useful when tuning OFFSET/SCALE against a reference meter.
 */
esp_err_t aht20_read_raw(float *temp_c, float *rh_pct);

/** Read calibrated temperature in °C. Returns ESP_ERR_INVALID_STATE if not init. */
esp_err_t aht20_read_temperature_c(float *temp_c);

/** Read calibrated relative humidity in %RH (0..100). Returns ESP_ERR_INVALID_STATE if not init. */
esp_err_t aht20_read_humidity_rh(float *rh_pct);

/**
 * Pause background AHT20 I2C access while ALS / expander owns the shared TP bus.
 * Nested; call with false to resume. Safe if AHT20 was never init.
 */
void aht20_pause_i2c(bool pause);

#ifdef __cplusplus
}
#endif
