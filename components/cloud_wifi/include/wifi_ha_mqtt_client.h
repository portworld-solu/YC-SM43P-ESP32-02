#pragma once

/**
 * @file wifi_ha_mqtt_client.h
 * @brief Local Home Assistant MQTT bridge for LVGL Hub panel.
 *
 * This is the display-capable path: HA → MQTT → hub_model → hub_ui (screen).
 * ESPHome on SM43P cannot drive the RGB/LVGL panel; use this firmware instead.
 */

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start after STA/ETH got IP. Idempotent. */
esp_err_t wifi_ha_mqtt_client_start(void);

/** Stop client (Wi-Fi drop / teardown). */
void wifi_ha_mqtt_client_stop(void);

/** Publish coalesced widget + sensor snapshot (any task; publish on MQTT task). */
void wifi_ha_mqtt_client_schedule_sync(void);

#ifdef __cplusplus
}
#endif
