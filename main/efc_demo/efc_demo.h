#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Build the ESP-EFC demo UI on the active LVGL screen.
 * Scans SPIFFS /spiffs/efc for .efc / .efc_z clips and loops the selected
 * clip via esp_efc_dec_* into an LVGL canvas (RGB565).
 */
esp_err_t efc_demo_start(void);

#ifdef __cplusplus
}
#endif
