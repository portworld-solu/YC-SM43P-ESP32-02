/**
 * @file app_zigbee_auto.h
 * @brief Lightweight Zigbee sensor→action automation (NVS-backed).
 *
 * Example: door contact open → room / all lights on.
 * Runs off the report path (bus_bridge); no LVGL work here.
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

#define APP_ZB_AUTO_MAX 8
#define APP_ZB_AUTO_SCENE_ID_MAX 12

typedef enum {
    APP_ZB_AUTO_TRIG_CONTACT_OPEN = 0, /**< 门磁打开 */
    APP_ZB_AUTO_TRIG_CONTACT_CLOSE,    /**< 门磁关闭 */
    APP_ZB_AUTO_TRIG_MOTION_ON,        /**< 人体/存在有人 */
    APP_ZB_AUTO_TRIG_MOTION_OFF,       /**< 无人 */
} app_zb_auto_trig_t;

typedef enum {
    APP_ZB_AUTO_ACT_ROOM_ON = 0,  /**< 传感器所在房间全开 */
    APP_ZB_AUTO_ACT_ROOM_OFF,     /**< 传感器所在房间全关 */
    APP_ZB_AUTO_ACT_ALL_ON,       /**< 全屋可控设备全开 */
    APP_ZB_AUTO_ACT_ALL_OFF,      /**< 全屋可控设备全关 */
    APP_ZB_AUTO_ACT_SCENE,        /**< 应用情景 id */
} app_zb_auto_act_t;

typedef struct {
    bool enabled;
    uint8_t trig;  /**< app_zb_auto_trig_t */
    uint8_t act;   /**< app_zb_auto_act_t */
    int8_t room;   /**< -1 = 用传感器所在房间；否则固定房间 */
    char scene_id[APP_ZB_AUTO_SCENE_ID_MAX];
} app_zb_auto_rule_t;

esp_err_t app_zigbee_auto_init(void);

/** Evaluate rules after a sensor widget state change. */
void app_zigbee_auto_on_sensor(hub_wtype_t type, int room, bool active);

size_t app_zigbee_auto_count(void);
const app_zb_auto_rule_t *app_zigbee_auto_at(size_t index);
esp_err_t app_zigbee_auto_set_enabled(size_t index, bool enabled);
esp_err_t app_zigbee_auto_save(void);

/** Short Chinese/English label for UI lists. */
const char *app_zigbee_auto_rule_label(const app_zb_auto_rule_t *r, bool zh);

#ifdef __cplusplus
}
#endif
