/**
 * @file app_zigbee_map.h
 * @brief Per-room / per-widget Zigbee binding (replaces Modbus point map).
 *
 * Primary config: app_zigbee_map_config.h (compile-time seed) + NVS when enabled.
 * UI widgets are rebuilt from bound map rows (short_addr != 0).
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

typedef enum {
    APP_ZB_ENC_ONOFF = 0,
    APP_ZB_ENC_LEVEL,
    APP_ZB_ENC_SENSOR, /**< read-only sensors — no TX encode */
} app_zb_encode_t;

/**
 * One command row for a Hub widget.
 * Match key: (room, slot). short_addr==0 → unbound (skip TX).
 */
typedef struct {
    bool enabled;
    int8_t room;
    int8_t slot;
    hub_wtype_t type;

    uint16_t short_addr; /**< Zigbee NWK address; 0 = unbound */
    uint8_t endpoint;    /**< 0 = device-level (all EPs); else single EP */
    uint8_t profile;     /**< reserved command family */
    bool poll;

    app_zb_encode_t encode;
} app_zigbee_binding_t;

esp_err_t app_zigbee_map_init(void);
esp_err_t app_zigbee_map_save(void);

const app_zigbee_binding_t *app_zigbee_map_table(size_t *out_count);
const app_zigbee_binding_t *app_zigbee_map_find(int room, int slot);
app_zigbee_binding_t *app_zigbee_map_get(int room, int slot);

/** Find enabled binding by short_addr + endpoint (for reports). */
const app_zigbee_binding_t *app_zigbee_map_find_by_addr(uint16_t short_addr, uint8_t ep);

void app_zigbee_map_suggest(int room, int slot, hub_wtype_t type, app_zigbee_binding_t *out);
void app_zigbee_map_ensure(int room, int slot, hub_wtype_t type);
void app_zigbee_map_on_widget_added(int room, int slot, hub_wtype_t type);
void app_zigbee_map_on_widget_removed(int room, int slot);
void app_zigbee_map_sync_model(void);

/** Rebuild hub_model widgets from bound map rows only. */
void app_zigbee_map_rebuild_model(void);

/**
 * Classify HA profile/device id → widget type + encode.
 * @param label_zh/en optional 16-char buffers for display class name
 */
void app_zigbee_classify(uint16_t profile_id, uint16_t device_id, hub_wtype_t *type,
                        app_zb_encode_t *enc, char *label_zh, size_t zh_sz, char *label_en,
                        size_t en_sz);

/**
 * Like classify, but prefer Simple_Desc input clusters (APP_ZB_CL_*) when present.
 * Chinese OEM sensors often report a wrong/custom device_id — clusters are authoritative.
 */
void app_zigbee_classify_ex(uint16_t profile_id, uint16_t device_id, uint16_t in_cl_mask,
                            hub_wtype_t *type, app_zb_encode_t *enc, char *label_zh, size_t zh_sz,
                            char *label_en, size_t en_sz);

/**
 * Append a device into room: create widget + bind map + save + rebuild.
 * @param name_zh optional; NULL → classified default + short addr suffix
 */
esp_err_t app_zigbee_map_bind_device(int room, uint16_t short_addr, uint8_t ep, hub_wtype_t type,
                                     const char *name_zh, const char *name_en);

/**
 * Bind runtime address into existing (room,slot); creates/enables row.
 * ep=0 means device-level (ctrl fans out to all Active_EPs).
 */
esp_err_t app_zigbee_map_bind(int room, int slot, uint16_t short_addr, uint8_t ep);

/** Update all bindings when a node rejoins with a new NWK address (same EUI64). */
void app_zigbee_map_remap_addr(uint16_t old_addr, uint16_t new_addr);

/** True if any enabled map row points at this NWK. */
bool app_zigbee_map_has_addr(uint16_t short_addr);

/** Clear all bindings for NWK, rebuild hub widgets, save NVS. */
void app_zigbee_map_clear_addr(uint16_t short_addr);

bool app_zigbee_map_encode(const app_zigbee_binding_t *b, const hub_widget_t *w, uint16_t *out_val);
bool app_zigbee_map_apply_val(const app_zigbee_binding_t *b, uint16_t val);

app_zb_encode_t app_zigbee_map_encode_for_type(hub_wtype_t type);

#ifdef __cplusplus
}
#endif
