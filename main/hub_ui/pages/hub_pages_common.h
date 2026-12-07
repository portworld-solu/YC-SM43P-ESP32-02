#pragma once

#include "lvgl.h"

#ifdef __cplusplus
extern "C" {
#endif

/** FE-shared pages (theme-agnostic IA; chrome via palette + theme_card_chrome). */
void hub_build_scenes(lv_obj_t *parent);
void hub_build_energy(lv_obj_t *parent);
void hub_build_gateway(lv_obj_t *parent);
void hub_build_points(lv_obj_t *parent);
/** FE TplMinimalHome — standby clock + 2×2 scene shortcuts. */
void hub_build_standby(lv_obj_t *parent);

/**
 * Indoor T/RH row: digits + hub_font units (°C / %RH). Shows "--" when no sample.
 * large_digits: Montserrat clock (home strip / standby).
 */
lv_obj_t *hub_climate_value_row_create_ex(lv_obj_t *parent, bool large_digits);
lv_obj_t *hub_climate_value_row_create(lv_obj_t *parent);
/**
 * Home climate card between gateway pills and rooms (not standby/熄屏 row).
 * Title + T left / RH right; fixed height; "--" until live sample. Tap → cal.
 */
lv_obj_t *hub_climate_home_strip_create(lv_obj_t *parent);

#ifdef __cplusplus
}
#endif
