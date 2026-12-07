/**
 * @file app_zigbee_scene.h
 * @brief Per-scene packs: linked Zigbee devices + optional sensor/env automation (NVS).
 *
 * Scenes list → detail editor configures which sub-devices run and which trigger
 * (contact / motion / temp / RH) may auto-apply the pack — no LVGL I/O here.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "hub_model.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_ZB_SCENE_COUNT 6
#define APP_ZB_SCENE_DEVS 24
#define APP_ZB_SCENE_ID_MAX 12

typedef enum {
    APP_ZB_SCENE_TRIG_NONE = 0,
    APP_ZB_SCENE_TRIG_CONTACT_OPEN,
    APP_ZB_SCENE_TRIG_CONTACT_CLOSE,
    APP_ZB_SCENE_TRIG_MOTION_ON,
    APP_ZB_SCENE_TRIG_MOTION_OFF,
    APP_ZB_SCENE_TRIG_TEMP_GT,
    APP_ZB_SCENE_TRIG_TEMP_LT,
    APP_ZB_SCENE_TRIG_RH_GT,
    APP_ZB_SCENE_TRIG_RH_LT,
} app_zb_scene_trig_t;

/** One linked device inside a scene pack (v3: NWK identity survives room/slot moves). */
typedef struct __attribute__((packed)) {
    uint16_t short_addr; /**< primary key across map rebuild / room moves */
    uint8_t room;        /**< cached UI slot (updated by sync_map) */
    uint8_t slot;
    uint8_t flags;  /**< bit0=linked, bit1=target_on */
    uint8_t level;  /**< 0..100 dimmer/RGB */
    uint8_t hue_q;  /**< 0..255 → degrees = hue_q * 360 / 255 */
    uint8_t sat;    /**< 0..100 */
    uint8_t ep;     /**< 0 = map/device-level; else single endpoint */
} app_zb_scene_dev_t;

#define APP_ZB_SCENE_DEV_LINKED (1u << 0)
#define APP_ZB_SCENE_DEV_ON (1u << 1)

typedef struct __attribute__((packed)) {
    char id[APP_ZB_SCENE_ID_MAX];
    uint8_t auto_en; /**< 1 = sensor/env may run this pack */
    uint8_t trig;    /**< app_zb_scene_trig_t */
    int8_t trig_room; /**< -1 = any room; else require sensor room */
    int16_t thr;     /**< temp °C or RH % for env triggers */
    uint8_t ndev;
    app_zb_scene_dev_t devs[APP_ZB_SCENE_DEVS];
} app_zb_scene_pack_t;

esp_err_t app_zigbee_scene_init(void);
/** Sync NVS commit (init / rare). Prefer flush for UI paths. */
esp_err_t app_zigbee_scene_save(void);
/**
 * Non-blocking persist: marks dirty and wakes a low-prio worker that writes
 * NVS after UI settle. Call after leaving SCENE_EDIT (never sync on LVGL).
 */
esp_err_t app_zigbee_scene_flush(void);

size_t app_zigbee_scene_count(void);
const app_zb_scene_pack_t *app_zigbee_scene_at(size_t index);
app_zb_scene_pack_t *app_zigbee_scene_get_mut(size_t index);
const app_zb_scene_pack_t *app_zigbee_scene_find(const char *id);
app_zb_scene_pack_t *app_zigbee_scene_find_mut(const char *id);

const char *app_zigbee_scene_builtin_id(size_t index);

void app_zigbee_scene_edit_set(const char *id);
const char *app_zigbee_scene_edit_id(void);

esp_err_t app_zigbee_scene_run(const char *id);

esp_err_t app_zigbee_scene_set_auto(const char *id, bool en);
esp_err_t app_zigbee_scene_set_trig(const char *id, app_zb_scene_trig_t trig, int16_t thr);

/** Preserve hue/sat/ep when only toggling link/on/level. */
esp_err_t app_zigbee_scene_set_dev(const char *id, int room, int slot, bool linked, bool on,
                                   uint8_t level);
esp_err_t app_zigbee_scene_set_dev_ex(const char *id, int room, int slot, bool linked, bool on,
                                      uint8_t level, uint8_t hue_q, uint8_t sat, uint8_t ep);

bool app_zigbee_scene_dev_linked(const char *id, int room, int slot);
bool app_zigbee_scene_dev_on(const char *id, int room, int slot);
uint8_t app_zigbee_scene_dev_level(const char *id, int room, int slot);
uint8_t app_zigbee_scene_dev_hue_q(const char *id, int room, int slot);
uint8_t app_zigbee_scene_dev_sat(const char *id, int room, int slot);
uint8_t app_zigbee_scene_dev_ep(const char *id, int room, int slot);

void app_zigbee_scene_link_stats(const char *id, int *out_acts, int *out_sensors);

/**
 * After map bind / rebuild / room move: remap scene rows by short_addr,
 * drop vanished devices, attach new actuators as unlinked entries.
 */
void app_zigbee_scene_sync_map(void);

void app_zigbee_scene_on_sensor(hub_wtype_t type, int room, int slot, bool active);
void app_zigbee_scene_on_climate(int temp_c, int rh);

const char *app_zigbee_scene_trig_label(app_zb_scene_trig_t trig, bool zh);

static inline int app_zigbee_scene_hue_q_to_deg(uint8_t hue_q)
{
    return (int)hue_q * 360 / 255;
}
static inline uint8_t app_zigbee_scene_hue_deg_to_q(int deg)
{
    if (deg < 0) {
        deg = 0;
    }
    if (deg > 360) {
        deg = 360;
    }
    return (uint8_t)(deg * 255 / 360);
}

#ifdef __cplusplus
}
#endif
