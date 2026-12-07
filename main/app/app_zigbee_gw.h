/**
 * @file app_zigbee_gw.h
 * @brief Zigbee coordinator gateway over UART0 (ZYZBP008 Zhiyi binary protocol).
 *
 * Product path: claim Zigbee mux permanently, then start this module.
 * Frame constants: app_zigbee_gw_proto.h; codec: app_zigbee_gw_frame.h.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_ZB_DEV_MAX       32
#define APP_ZB_DEV_NAME_MAX  24
#define APP_ZB_EP_MAX        8

/**
 * One physical Zigbee node (keyed by EUI64 when known).
 * Multi-endpoint devices (2/3-gang) keep a single row; `eps[]` lists Active_EPs.
 * `endpoint` is the primary (first) EP used for bind/classify; ctrl with ep=0
 * fans out OnOff/Level to every entry in `eps[]`.
 */
/** Bitmask of HA input clusters from Simple_Desc (RAM; used for classify + post-join). */
#define APP_ZB_CL_TEMP   (1u << 0) /* 0x0402 */
#define APP_ZB_CL_HUM    (1u << 1) /* 0x0405 */
#define APP_ZB_CL_OCC    (1u << 2) /* 0x0406 */
#define APP_ZB_CL_IAS    (1u << 3) /* 0x0500 */
#define APP_ZB_CL_POWER  (1u << 4) /* 0x0001 */
#define APP_ZB_CL_ONOFF  (1u << 5) /* 0x0006 */
#define APP_ZB_CL_LEVEL  (1u << 6) /* 0x0008 */
#define APP_ZB_CL_COLOR  (1u << 7) /* 0x0300 */
#define APP_ZB_CL_SENSOR (APP_ZB_CL_TEMP | APP_ZB_CL_HUM | APP_ZB_CL_OCC | APP_ZB_CL_IAS)

/** IAS Zone Type (ZCL) — used to split contact vs PIR vs presence. */
#define APP_ZB_IAS_ZONE_MOTION   0x000Du /* Motion sensor (PIR) */
#define APP_ZB_IAS_ZONE_CONTACT  0x0015u /* Contact switch */
#define APP_ZB_IAS_ZONE_PRESENCE 0x0115u /* some OEM presence; treat as motion */

typedef struct {
    uint16_t short_addr;
    uint8_t endpoint; /**< primary EP (eps[0]); 0 until discovered */
    uint8_t ep_count;
    uint8_t eps[APP_ZB_EP_MAX];
    uint8_t on_mask; /**< bit i ↔ eps[i] OnOff (RAM; multi-gang UI) */
    uint8_t on_known; /**< bit i set once that EP reported / we commanded */
    uint8_t node_type; /**< APP_ZB_NODE_* from join notify */
    uint8_t mac[8];
    uint16_t profile_id;
    uint16_t device_id;
    uint16_t in_cl_mask; /**< APP_ZB_CL_* from last Simple_Desc */
    uint16_t ias_zone_type; /**< from Zone Enroll; 0 = unknown */
    char name[APP_ZB_DEV_NAME_MAX];
    bool online;
    /** FreeRTOS ticks of last real presence (join / ZCL / ZDO rsp). 0 = never. */
    uint32_t last_seen_tick;
} app_zigbee_dev_t;

/** Unsolicited ZCL report / IAS notification kind. */
typedef enum {
    APP_ZB_REP_ONOFF = 0,  /**< value 0/1 */
    APP_ZB_REP_LEVEL = 1,  /**< brightness 0..100 */
    APP_ZB_REP_TEMP_C = 2, /**< temperature °C (may be negative) */
    APP_ZB_REP_RH = 3,     /**< relative humidity 0..100 */
    APP_ZB_REP_BINARY = 4, /**< contact open / motion detected 0/1 */
} app_zb_report_kind_t;

typedef void (*app_zigbee_report_cb_t)(uint16_t short_addr, uint8_t ep, app_zb_report_kind_t kind,
                                      int32_t value, void *user);

/** Claim UART0 Zigbee path, open UART, binary probe, start RX task. Idempotent. */
esp_err_t app_zigbee_gw_start(void);

/**
 * UI「打开串口」: ensure UART/mux up, recover ASH/FE link, log coordinator identity.
 * Safe to call repeatedly.
 */
esp_err_t app_zigbee_gw_open_uart(void);

bool app_zigbee_gw_is_ready(void);

/** True after a successful UART exchange with ZYZBP008 (version / net-up / ACK). */
bool app_zigbee_gw_link_ok(void);

void app_zigbee_gw_set_report_cb(app_zigbee_report_cb_t cb, void *user);

/** Open join window (seconds). 0 closes; 1..254 open duration. UI「打开网络」. */
esp_err_t app_zigbee_gw_permit_join(uint8_t seconds);

/**
 * Refresh / re-query endpoints for devices already in the RAM table
 * (populated from join notify 02/82). No coordinator "GLIST".
 */
esp_err_t app_zigbee_gw_refresh_devices(void);

/** UI「查询端点」≈知易 02/03 — Active_EP for NWK (queues ZDO / FE). */
esp_err_t app_zigbee_gw_query_eps(uint16_t short_addr);

/** UI「查询MAC」≈知易 02/06 — IEEE_addr for NWK. */
esp_err_t app_zigbee_gw_query_mac(uint16_t short_addr);

/** UI「查询类型」≈知易 02/04 — Simple_Desc for NWK+ep (ep=0 → use 1). */
esp_err_t app_zigbee_gw_query_simple(uint16_t short_addr, uint8_t ep);

size_t app_zigbee_gw_device_count(void);
const app_zigbee_dev_t *app_zigbee_gw_device_at(size_t index);

/**
 * Map a possibly-stale NWK to the live short address (after rejoin merge).
 * Returns 0 if unknown / offline-only ghost.
 */
uint16_t app_zigbee_gw_resolve_nwk(uint16_t short_addr);

/** Seconds left in the open join window (0 = closed). For UI countdown. */
uint16_t app_zigbee_gw_join_remaining_s(void);

/** Log discovered devices (tag zb_gw). */
void app_zigbee_gw_log_devices(void);

/**
 * Bind a discovered device to hub (room,slot) via app_zigbee_map.
 * Updates map in RAM; caller may persist if NVS enabled.
 */
esp_err_t app_zigbee_gw_bind_to_slot(uint16_t short_addr, uint8_t ep, int room, int slot);

/**
 * ZCL OnOff. ep=0 → device-level: send to every discovered endpoint on that NWK.
 * ep!=0 → single endpoint only.
 */
esp_err_t app_zigbee_gw_ctrl_onoff(uint16_t short_addr, uint8_t ep, bool on);
/** ZCL OnOff Toggle (0x02). ep=0 fans out like ctrl_onoff. */
esp_err_t app_zigbee_gw_ctrl_toggle(uint16_t short_addr, uint8_t ep);

/** Last known OnOff for one EP (false if unknown). */
bool app_zigbee_gw_ep_is_on(uint16_t short_addr, uint8_t ep);
/** True if we have a report/command sample for that EP. */
bool app_zigbee_gw_ep_on_known(uint16_t short_addr, uint8_t ep);
/** Record OnOff sample (report or optimistic TX). */
void app_zigbee_gw_ep_note_onoff(uint16_t short_addr, uint8_t ep, bool on);
/** Any known EP on this NWK is On (multi-gang aggregate). */
bool app_zigbee_gw_any_ep_on(uint16_t short_addr);
/** ZCL Level. ep=0 fans out like ctrl_onoff. */
esp_err_t app_zigbee_gw_ctrl_level(uint16_t short_addr, uint8_t ep, uint8_t level_0_100);
/** ZCL Color Control MoveToHueAndSaturation. hue/sat 0..254. ep=0 fans out. */
esp_err_t app_zigbee_gw_ctrl_color_hs(uint16_t short_addr, uint8_t ep, uint8_t hue_0_254,
                                      uint8_t sat_0_254);
/** ZCL Color Control MoveToColorTemperature (mireds, typically 153..500). */
esp_err_t app_zigbee_gw_ctrl_color_temp(uint16_t short_addr, uint8_t ep, uint16_t mireds);

/**
 * Optional poll: read OnOff (out 0/1) or Level (out 0..100).
 * encode_onoff: true → OnOff cluster; false → Level.
 */
esp_err_t app_zigbee_gw_read_state(uint16_t short_addr, uint8_t ep, bool encode_onoff,
                                   uint16_t *out_val);

/**
 * Fire-and-forget ZCL Read Attributes for Temp(0x0402) + Humidity(0x0405).
 * Responses arrive via report callback (no blocking wait).
 */
esp_err_t app_zigbee_gw_request_climate(uint16_t short_addr, uint8_t ep);

/** Update hub_model proto slot id "zigbee" (or fallback index 2). */
void app_zigbee_gw_update_hub_health(bool link_ok, int health, bool post_ui_refresh);

#ifdef __cplusplus
}
#endif
