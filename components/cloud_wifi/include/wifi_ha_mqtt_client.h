#pragma once

/**
 * @file wifi_ha_mqtt_client.h
 * @brief Local Home Assistant MQTT bridge for LVGL Hub panel.
 *
 * This is the display-capable path: HA → MQTT → hub_model → hub_ui (screen).
 * ESPHome on SM43P cannot drive the RGB/LVGL panel; use this firmware instead.
 */

#include <stdbool.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start after STA/ETH got IP. Idempotent. */
esp_err_t wifi_ha_mqtt_client_start(void);

/** Stop client (Wi-Fi drop / teardown). */
void wifi_ha_mqtt_client_stop(void);

/** True while the MQTT client handle is active. */
bool wifi_ha_mqtt_client_is_started(void);

/** User preference (NVS hub_svc/ha_mqtt). Default true when feature compiled. */
bool wifi_ha_mqtt_client_user_enabled(void);

/** Persist preference; stop when false, start when true and network has IP. */
void wifi_ha_mqtt_client_set_user_enabled(bool enable);

/** Publish coalesced widget + sensor snapshot (any task; publish on MQTT task). */
void wifi_ha_mqtt_client_schedule_sync(void);

#ifdef __cplusplus
}
#endif
