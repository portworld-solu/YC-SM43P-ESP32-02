/**
 * @file hub_zb_ui.h
 * @brief Zigbee join / classify / assign-to-room UI (shared across themes).
 */
#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Zigbee gateway page: permit join, device list, room assign. */
void hub_build_zigbee(lv_obj_t *parent);

/**
 * Fill a 2-column grid with visible rooms only.
 * If none: one CTA button to Zigbee gateway.
 * Uses hub_model_set_room + hub_ui_go(ROOM).
 */
void hub_home_fill_visible_rooms(lv_obj_t *grid);

#ifdef __cplusplus
}
#endif
