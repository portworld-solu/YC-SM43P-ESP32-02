#include "hub_pages_common.h"

#include "hub_ui.h"
#include "hub_theme.h"
#include "hub_font.h"
#include "hub_model.h"
#include "hub_icons.h"
#include "hub_device_ui.h"
#include "hub_i18n.h"
#include "hub_climate_offset.h"
#include "hub_zb_ui.h"
#include "app_zigbee_gw.h"
#include "app_zigbee_map.h"
#include "app_zigbee_scene.h"
#include "app_bus_bridge.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

static void go_cb(lv_event_t *e)
{
    hub_ui_go((hub_route_t)(uintptr_t)lv_event_get_user_data(e));
}

static void back_cb(lv_event_t *e)
{
    (void)e;
    hub_ui_back();
}

static void scene_cb(lv_event_t *e)
{
    const char *id = (const char *)lv_event_get_user_data(e);
    (void)app_zigbee_scene_run(id);
    hub_ui_refresh();
}

static void scene_open_edit_cb(lv_event_t *e)
{
    const char *id = (const char *)lv_event_get_user_data(e);
    app_zigbee_scene_edit_set(id);
    hub_ui_go(HUB_ROUTE_SCENE_EDIT);
}

static void scene_run_btn_cb(lv_event_t *e)
{
    const char *id = (const char *)lv_event_get_user_data(e);
    (void)app_zigbee_scene_run(id);
    hub_ui_refresh();
}

static lv_obj_t *s_se_body;
static lv_obj_t *s_se_content;
static lv_obj_t *s_se_auto_btn;
static lv_obj_t *s_se_auto_lbl;
static lv_obj_t *s_se_thr_lbl;
static lv_obj_t *s_se_thr_row;
static lv_obj_t *s_se_trig_btns[9];
static lv_coord_t s_se_scroll_y;

typedef struct {
    int8_t room;
    int8_t slot;
} scene_dev_key_t;

static scene_dev_key_t s_dev_keys[HUB_ROOM_COUNT * HUB_WIDGET_MAX];
static size_t s_dev_key_n;

typedef struct {
    scene_dev_key_t key;
    int8_t delta;
} scene_level_ud_t;

static scene_level_ud_t s_level_uds[HUB_ROOM_COUNT * HUB_WIDGET_MAX];
static size_t s_level_ud_n;

typedef struct {
    scene_dev_key_t key;
    uint8_t hue_q;
    uint8_t sat;
} scene_color_ud_t;

static scene_color_ud_t s_color_uds[32];
static size_t s_color_ud_n;

typedef struct {
    scene_dev_key_t key;
    uint8_t ep;
} scene_ep_ud_t;

static scene_ep_ud_t s_ep_uds[48];
static size_t s_ep_ud_n;

/** Live refs so taps paint in-place — lv_obj_clean is what tears SCENE_EDIT. */
typedef struct {
    scene_dev_key_t key;
    lv_obj_t *card;
    lv_obj_t *chk;
    lv_obj_t *chk_lbl;
    lv_obj_t *tgt_on;
    lv_obj_t *tgt_on_lbl;
    lv_obj_t *tgt_off;
    lv_obj_t *tgt_off_lbl;
    lv_obj_t *extras; /**< level / color / ep — hidden when unlinked */
    lv_obj_t *lvl_lbl;
    lv_obj_t *color_btns[5];
    uint8_t color_hue_q[5];
    uint8_t color_sat[5];
    uint8_t n_color;
    lv_obj_t *ep_btns[1 + APP_ZB_EP_MAX];
    uint8_t ep_vals[1 + APP_ZB_EP_MAX];
    uint8_t n_ep;
    bool sensor;
    bool dimmable;
    bool extras_shown; /**< last HIDDEN state — only toggle on change (no layout thrash) */
    bool linked_vis;
    bool on_vis;
    char name_left[40];
} scene_row_ui_t;
static int8_t s_se_thr_shown = -1; /* -1 unknown, 0 hidden, 1 shown */

typedef struct {
    scene_dev_key_t key;
    uint8_t want_on; /**< 1=开 chip, 0=关 chip */
} scene_tgt_ud_t;

static scene_tgt_ud_t s_tgt_uds[HUB_ROOM_COUNT * HUB_WIDGET_MAX];
static size_t s_tgt_ud_n;

static scene_row_ui_t s_rows[24];
static size_t s_row_n;

static void scene_paint_thr(void); /* used by scene_paint_trig */

static void style_sel_chip(lv_obj_t *btn, lv_obj_t *lbl, bool on)
{
    const hub_palette_t *p = hub_palette();
    if (!btn) {
        return;
    }
    lv_obj_set_style_bg_color(btn, on ? p->accent : p->bg_elev, 0);
    if (lbl) {
        hub_style_label(lbl, on ? p->ink_on : p->t2, hub_font());
    }
}

static scene_row_ui_t *scene_row_find(int room, int slot)
{
    for (size_t i = 0; i < s_row_n; i++) {
        if (s_rows[i].key.room == room && s_rows[i].key.slot == slot) {
            return &s_rows[i];
        }
    }
    return NULL;
}

static void scene_paint_row(scene_row_ui_t *r)
{
    if (!r || !r->card || !lv_obj_is_valid(r->card)) {
        return;
    }
    const hub_palette_t *p = hub_palette();
    const char *id = app_zigbee_scene_edit_id();
    bool linked = app_zigbee_scene_dev_linked(id, r->key.room, r->key.slot);
    bool on = app_zigbee_scene_dev_on(id, r->key.room, r->key.slot);
    uint8_t level = app_zigbee_scene_dev_level(id, r->key.room, r->key.slot);
    uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, r->key.room, r->key.slot);
    uint8_t sat = app_zigbee_scene_dev_sat(id, r->key.room, r->key.slot);
    uint8_t ep = app_zigbee_scene_dev_ep(id, r->key.room, r->key.slot);
    const bool link_changed = (linked != r->linked_vis);
    const bool on_changed = (on != r->on_vis);

    /* No disp invalidation gate — a missed re-enable freezes the whole panel. */
    if (link_changed) {
        lv_obj_set_style_bg_color(r->card, linked ? p->bg_elev : p->bg_card, 0);
        lv_obj_set_style_border_width(r->card, linked ? 2 : 1, 0);
        lv_obj_set_style_border_color(r->card, linked ? p->accent : p->line, 0);
        if (r->chk) {
            lv_obj_set_style_bg_color(
                r->chk, linked ? lv_color_mix(p->accent, p->bg_card, LV_OPA_30) : p->bg_elev, 0);
        }
        if (r->chk_lbl) {
            char chk_txt[48];
            snprintf(chk_txt, sizeof(chk_txt), "%s %s", linked ? "[x]" : "[ ]", r->name_left);
            lv_label_set_text(r->chk_lbl, chk_txt);
        }
        if (r->extras) {
            if (linked) {
                lv_obj_clear_flag(r->extras, LV_OBJ_FLAG_HIDDEN);
            } else {
                lv_obj_add_flag(r->extras, LV_OBJ_FLAG_HIDDEN);
            }
            r->extras_shown = linked;
        }
        r->linked_vis = linked;
        lv_obj_invalidate(r->card);
    }
    if (on_changed || link_changed) {
        style_sel_chip(r->tgt_on, r->tgt_on_lbl, on);
        style_sel_chip(r->tgt_off, r->tgt_off_lbl, !on);
        r->on_vis = on;
        if (r->tgt_on) {
            lv_obj_invalidate(r->tgt_on);
        }
        if (r->tgt_off) {
            lv_obj_invalidate(r->tgt_off);
        }
    }
    if (r->lvl_lbl && r->extras_shown) {
        bool zh = hub_model()->settings.lang_zh;
        char lb[24];
        snprintf(lb, sizeof(lb), zh ? "亮度%d%%" : "Lvl %d%%", (int)level);
        const char *cur = lv_label_get_text(r->lvl_lbl);
        if (!cur || strcmp(cur, lb) != 0) {
            lv_label_set_text(r->lvl_lbl, lb);
        }
    }
    if (r->extras_shown) {
        for (uint8_t i = 0; i < r->n_color; i++) {
            bool sel = (r->color_hue_q[i] == hue_q && r->color_sat[i] == sat);
            lv_obj_t *lbl = r->color_btns[i] ? lv_obj_get_child(r->color_btns[i], 0) : NULL;
            style_sel_chip(r->color_btns[i], lbl, sel);
        }
        for (uint8_t i = 0; i < r->n_ep; i++) {
            bool sel = (r->ep_vals[i] == ep);
            lv_obj_t *lbl = r->ep_btns[i] ? lv_obj_get_child(r->ep_btns[i], 0) : NULL;
            style_sel_chip(r->ep_btns[i], lbl, sel);
        }
        if (!link_changed && r->extras) {
            lv_obj_invalidate(r->extras);
        }
    }
}

static void scene_paint_trig(void)
{
    const app_zb_scene_pack_t *pack = app_zigbee_scene_find(app_zigbee_scene_edit_id());
    app_zb_scene_trig_t cur = pack ? (app_zb_scene_trig_t)pack->trig : APP_ZB_SCENE_TRIG_NONE;
    static const app_zb_scene_trig_t trigs[] = {
        APP_ZB_SCENE_TRIG_NONE,          APP_ZB_SCENE_TRIG_CONTACT_OPEN,
        APP_ZB_SCENE_TRIG_CONTACT_CLOSE, APP_ZB_SCENE_TRIG_MOTION_ON,
        APP_ZB_SCENE_TRIG_MOTION_OFF,    APP_ZB_SCENE_TRIG_TEMP_GT,
        APP_ZB_SCENE_TRIG_TEMP_LT,       APP_ZB_SCENE_TRIG_RH_GT,
        APP_ZB_SCENE_TRIG_RH_LT,
    };
    for (size_t i = 0; i < sizeof(trigs) / sizeof(trigs[0]); i++) {
        if (!s_se_trig_btns[i]) {
            continue;
        }
        bool on = (cur == trigs[i]);
        lv_obj_t *lbl = lv_obj_get_child(s_se_trig_btns[i], 0);
        style_sel_chip(s_se_trig_btns[i], lbl, on);
        lv_obj_invalidate(s_se_trig_btns[i]);
    }
    bool need_thr = (cur == APP_ZB_SCENE_TRIG_TEMP_GT || cur == APP_ZB_SCENE_TRIG_TEMP_LT ||
                     cur == APP_ZB_SCENE_TRIG_RH_GT || cur == APP_ZB_SCENE_TRIG_RH_LT);
    if (s_se_thr_row) {
        int8_t want = need_thr ? 1 : 0;
        if (s_se_thr_shown != want) {
            if (need_thr) {
                lv_obj_clear_flag(s_se_thr_row, LV_OBJ_FLAG_HIDDEN);
                scene_paint_thr();
            } else {
                lv_obj_add_flag(s_se_thr_row, LV_OBJ_FLAG_HIDDEN);
            }
            s_se_thr_shown = want;
            lv_obj_invalidate(s_se_thr_row);
        } else if (need_thr) {
            scene_paint_thr();
            lv_obj_invalidate(s_se_thr_row);
        }
    }
}

static void scene_edit_fill_content(lv_obj_t *content); /* below */

static void scene_paint_auto(void)
{
    const hub_palette_t *pal = hub_palette();
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(app_zigbee_scene_edit_id());
    if (!s_se_auto_btn || !s_se_auto_lbl || !p) {
        return;
    }
    bool on = p->auto_en != 0;
    lv_obj_set_style_bg_color(s_se_auto_btn, on ? pal->accent : pal->bg_elev, 0);
    lv_label_set_text(s_se_auto_lbl, on ? hub_tr("自动开", "Auto ON") : hub_tr("自动关", "Auto OFF"));
    hub_style_label(s_se_auto_lbl, on ? pal->ink_on : pal->t3, hub_font());
}

static void scene_paint_thr(void)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(app_zigbee_scene_edit_id());
    if (!s_se_thr_lbl || !p) {
        return;
    }
    bool zh = hub_model()->settings.lang_zh;
    char thr_lbl[40];
    if (p->trig == APP_ZB_SCENE_TRIG_RH_GT || p->trig == APP_ZB_SCENE_TRIG_RH_LT) {
        snprintf(thr_lbl, sizeof(thr_lbl), zh ? "阈值 %d%s" : "Thr %d%s", (int)p->thr,
                 HUB_UNIT_RH_FULL);
    } else {
        snprintf(thr_lbl, sizeof(thr_lbl), zh ? "阈值 %d%s" : "Thr %d%s", (int)p->thr, HUB_UNIT_C);
    }
    lv_label_set_text(s_se_thr_lbl, thr_lbl);
}

/** Full content rebuild — rare (map change). Prefer scene_paint_* for taps. */
static void scene_edit_reload(void)
{
    if (!s_se_content || !s_se_body || !lv_obj_is_valid(s_se_content)) {
        hub_ui_refresh_edit_deferred(90);
        return;
    }
    s_se_scroll_y = lv_obj_get_scroll_y(s_se_body);
    lv_disp_t *disp = lv_disp_get_default();
    if (disp) {
        lv_disp_enable_invalidation(disp, false);
    }
    lv_obj_clean(s_se_content);
    s_dev_key_n = 0;
    s_level_ud_n = 0;
    s_color_ud_n = 0;
    s_ep_ud_n = 0;
    s_tgt_ud_n = 0;
    s_row_n = 0;
    s_se_thr_lbl = NULL;
    s_se_thr_row = NULL;
    s_se_thr_shown = -1;
    memset(s_se_trig_btns, 0, sizeof(s_se_trig_btns));
    scene_edit_fill_content(s_se_content);
    scene_paint_auto();
    if (disp) {
        lv_disp_enable_invalidation(disp, true);
        lv_obj_invalidate(s_se_content);
    }
    lv_obj_update_layout(s_se_body);
    lv_obj_scroll_to_y(s_se_body, s_se_scroll_y, LV_ANIM_OFF);
}

static void scene_auto_cb(lv_event_t *e)
{
    (void)e;
    const char *id = app_zigbee_scene_edit_id();
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (p) {
        (void)app_zigbee_scene_set_auto(id, !p->auto_en);
        scene_paint_auto();
    }
}

static void scene_trig_cb(lv_event_t *e)
{
    app_zb_scene_trig_t trig = (app_zb_scene_trig_t)(uintptr_t)lv_event_get_user_data(e);
    const char *id = app_zigbee_scene_edit_id();
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    int16_t thr = p ? p->thr : 28;
    (void)app_zigbee_scene_set_trig(id, trig, thr);
    scene_paint_trig(); /* in-place — no clean/rebuild tear */
}

static void scene_thr_cb(lv_event_t *e)
{
    int dir = (int)(intptr_t)lv_event_get_user_data(e);
    const char *id = app_zigbee_scene_edit_id();
    app_zb_scene_pack_t *p = app_zigbee_scene_find_mut(id);
    if (!p) {
        return;
    }
    int16_t thr = p->thr + (int16_t)dir;
    if (p->trig == APP_ZB_SCENE_TRIG_RH_GT || p->trig == APP_ZB_SCENE_TRIG_RH_LT) {
        if (thr < 0) {
            thr = 0;
        }
        if (thr > 100) {
            thr = 100;
        }
    } else {
        if (thr < -10) {
            thr = -10;
        }
        if (thr > 50) {
            thr = 50;
        }
    }
    (void)app_zigbee_scene_set_trig(id, (app_zb_scene_trig_t)p->trig, thr);
    scene_paint_thr();
}

static scene_dev_key_t *scene_dev_key_alloc(int room, int slot)
{
    if (s_dev_key_n >= sizeof(s_dev_keys) / sizeof(s_dev_keys[0])) {
        return NULL;
    }
    scene_dev_key_t *k = &s_dev_keys[s_dev_key_n++];
    k->room = (int8_t)room;
    k->slot = (int8_t)slot;
    return k;
}

static void scene_link_cb(lv_event_t *e)
{
    scene_dev_key_t *k = (scene_dev_key_t *)lv_event_get_user_data(e);
    if (!k) {
        return;
    }
    const char *id = app_zigbee_scene_edit_id();
    bool linked = app_zigbee_scene_dev_linked(id, k->room, k->slot);
    bool on = app_zigbee_scene_dev_on(id, k->room, k->slot);
    uint8_t level = app_zigbee_scene_dev_level(id, k->room, k->slot);
    uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, k->room, k->slot);
    uint8_t sat = app_zigbee_scene_dev_sat(id, k->room, k->slot);
    uint8_t ep = app_zigbee_scene_dev_ep(id, k->room, k->slot);
    (void)app_zigbee_scene_set_dev_ex(id, k->room, k->slot, !linked, on, level, hue_q, sat, ep);
    scene_row_ui_t *row = scene_row_find(k->room, k->slot);
    if (row) {
        scene_paint_row(row);
    }
    /* Never full rebuild on tap — NVS is deferred; paint only. */
}

static scene_tgt_ud_t *scene_tgt_ud_alloc(int room, int slot, bool want_on)
{
    if (s_tgt_ud_n >= sizeof(s_tgt_uds) / sizeof(s_tgt_uds[0])) {
        return NULL;
    }
    scene_tgt_ud_t *u = &s_tgt_uds[s_tgt_ud_n++];
    u->key.room = (int8_t)room;
    u->key.slot = (int8_t)slot;
    u->want_on = want_on ? 1u : 0u;
    return u;
}

static void scene_target_cb(lv_event_t *e)
{
    scene_tgt_ud_t *u = (scene_tgt_ud_t *)lv_event_get_user_data(e);
    if (!u) {
        return;
    }
    const char *id = app_zigbee_scene_edit_id();
    bool linked = app_zigbee_scene_dev_linked(id, u->key.room, u->key.slot);
    uint8_t level = app_zigbee_scene_dev_level(id, u->key.room, u->key.slot);
    uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, u->key.room, u->key.slot);
    uint8_t sat = app_zigbee_scene_dev_sat(id, u->key.room, u->key.slot);
    uint8_t ep = app_zigbee_scene_dev_ep(id, u->key.room, u->key.slot);
    (void)app_zigbee_scene_set_dev_ex(id, u->key.room, u->key.slot, linked, u->want_on != 0, level,
                                      hue_q, sat, ep);
    scene_row_ui_t *row = scene_row_find(u->key.room, u->key.slot);
    if (row) {
        scene_paint_row(row);
    }
}

static scene_level_ud_t *scene_level_ud_alloc(int room, int slot, int delta)
{
    if (s_level_ud_n >= sizeof(s_level_uds) / sizeof(s_level_uds[0])) {
        return NULL;
    }
    scene_level_ud_t *u = &s_level_uds[s_level_ud_n++];
    u->key.room = (int8_t)room;
    u->key.slot = (int8_t)slot;
    u->delta = (int8_t)delta;
    return u;
}

static void scene_level_step_cb(lv_event_t *e)
{
    scene_level_ud_t *u = (scene_level_ud_t *)lv_event_get_user_data(e);
    if (!u) {
        return;
    }
    const char *id = app_zigbee_scene_edit_id();
    bool linked = app_zigbee_scene_dev_linked(id, u->key.room, u->key.slot);
    bool on = app_zigbee_scene_dev_on(id, u->key.room, u->key.slot);
    int level = (int)app_zigbee_scene_dev_level(id, u->key.room, u->key.slot) + u->delta;
    if (level < 1) {
        level = 1;
    }
    if (level > 100) {
        level = 100;
    }
    uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, u->key.room, u->key.slot);
    uint8_t sat = app_zigbee_scene_dev_sat(id, u->key.room, u->key.slot);
    uint8_t ep = app_zigbee_scene_dev_ep(id, u->key.room, u->key.slot);
    (void)linked;
    (void)app_zigbee_scene_set_dev_ex(id, u->key.room, u->key.slot, true, on || (level > 0),
                                      (uint8_t)level, hue_q, sat, ep);
    scene_row_ui_t *row = scene_row_find(u->key.room, u->key.slot);
    if (row) {
        scene_paint_row(row);
    }
}

static scene_color_ud_t *scene_color_ud_alloc(int room, int slot, int deg, uint8_t sat)
{
    if (s_color_ud_n >= sizeof(s_color_uds) / sizeof(s_color_uds[0])) {
        return NULL;
    }
    scene_color_ud_t *u = &s_color_uds[s_color_ud_n++];
    u->key.room = (int8_t)room;
    u->key.slot = (int8_t)slot;
    u->hue_q = app_zigbee_scene_hue_deg_to_q(deg);
    u->sat = sat;
    return u;
}

static void scene_color_cb(lv_event_t *e)
{
    scene_color_ud_t *u = (scene_color_ud_t *)lv_event_get_user_data(e);
    if (!u) {
        return;
    }
    const char *id = app_zigbee_scene_edit_id();
    bool linked = true;
    bool on = true;
    uint8_t level = app_zigbee_scene_dev_level(id, u->key.room, u->key.slot);
    if (level < 1) {
        level = 20;
    }
    uint8_t ep = app_zigbee_scene_dev_ep(id, u->key.room, u->key.slot);
    (void)app_zigbee_scene_set_dev_ex(id, u->key.room, u->key.slot, linked, on, level, u->hue_q,
                                      u->sat, ep);
    scene_row_ui_t *row = scene_row_find(u->key.room, u->key.slot);
    if (row) {
        scene_paint_row(row);
    }
}

static scene_ep_ud_t *scene_ep_ud_alloc(int room, int slot, uint8_t ep)
{
    if (s_ep_ud_n >= sizeof(s_ep_uds) / sizeof(s_ep_uds[0])) {
        return NULL;
    }
    scene_ep_ud_t *u = &s_ep_uds[s_ep_ud_n++];
    u->key.room = (int8_t)room;
    u->key.slot = (int8_t)slot;
    u->ep = ep;
    return u;
}

static void scene_ep_cb(lv_event_t *e)
{
    scene_ep_ud_t *u = (scene_ep_ud_t *)lv_event_get_user_data(e);
    if (!u) {
        return;
    }
    const char *id = app_zigbee_scene_edit_id();
    bool linked = true;
    bool on = app_zigbee_scene_dev_on(id, u->key.room, u->key.slot);
    uint8_t level = app_zigbee_scene_dev_level(id, u->key.room, u->key.slot);
    uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, u->key.room, u->key.slot);
    uint8_t sat = app_zigbee_scene_dev_sat(id, u->key.room, u->key.slot);
    (void)app_zigbee_scene_set_dev_ex(id, u->key.room, u->key.slot, linked, on, level, hue_q, sat,
                                      u->ep);
    scene_row_ui_t *row = scene_row_find(u->key.room, u->key.slot);
    if (row) {
        scene_paint_row(row);
    }
}

static const app_zigbee_dev_t *scene_find_gw_dev(uint16_t addr)
{
    size_t n = app_zigbee_gw_device_count();
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_dev_t *d = app_zigbee_gw_device_at(i);
        if (d && d->short_addr == addr) {
            return d;
        }
    }
    return NULL;
}

static void proto_cb(lv_event_t *e)
{
    const char *id = (const char *)lv_event_get_user_data(e);
    if (id && strcmp(id, "wifi") == 0) {
        hub_ui_go(HUB_ROUTE_NETWORK);
        return;
    }
    hub_model_toggle_proto(id);
    hub_ui_refresh();
}

static lv_obj_t *mk(lv_obj_t *par, const char *txt, lv_color_t c)
{
    lv_obj_t *l = lv_label_create(par);
    lv_label_set_text(l, txt ? txt : "");
    hub_style_label(l, c, hub_font());
    return l;
}

/** HubScenesPage — scrollable list (tap → edit; 执行 → run). */
void hub_build_scenes(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    hub_model_t *m = hub_model();
    bool zh = m->settings.lang_zh;
    (void)app_zigbee_scene_init();

    lv_obj_t *shell = hub_shell_create(parent, hub_tr("情景", "Scenes"), true);
    lv_obj_t *body = hub_shell_body(shell);
    hub_shell_set_dots(shell, 4, 2);

    char right[64];
    snprintf(right, sizeof(right), hub_tr("当前:%s  点卡片设置", "Now:%s  tap card"),
             hub_model_scene_label(m->active_scene));
    lv_obj_t *hint = mk(body, right, p->accent);
    lv_label_set_long_mode(hint, LV_LABEL_LONG_DOT);
    lv_obj_set_width(hint, LV_PCT(100));

    struct {
        const char *id;
        hub_ico_t ico;
        lv_color_t hue;
    } sc[] = {
        { "home", HUB_ICO_HOME, LV_COLOR_MAKE(52, 211, 153) },
        { "away", HUB_ICO_AWAY, LV_COLOR_MAKE(245, 158, 11) },
        { "movie", HUB_ICO_MOON, LV_COLOR_MAKE(129, 140, 248) },
        { "sleep", HUB_ICO_MOON_SLEEP, LV_COLOR_MAKE(45, 212, 191) },
        { "guest", HUB_ICO_BULB, LV_COLOR_MAKE(234, 179, 8) },
        { "eco", HUB_ICO_GAUGE, LV_COLOR_MAKE(34, 211, 238) },
    };

    for (int i = 0; i < 6; i++) {
        const char *id = sc[i].id;
        bool active = strcmp(m->active_scene, id) == 0;
        const app_zb_scene_pack_t *pack = app_zigbee_scene_find(id);
        int n_act = 0, n_sen = 0;
        app_zigbee_scene_link_stats(id, &n_act, &n_sen);

        lv_obj_t *row = lv_btn_create(body);
        lv_obj_remove_style_all(row);
        hub_apply_card(row, active);
        theme_card_chrome(row, active);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, zh ? 72 : 64);
        lv_obj_set_style_pad_hor(row, 10, 0);
        lv_obj_set_style_pad_ver(row, 8, 0);
        if (active) {
            lv_obj_set_style_border_color(row, sc[i].hue, 0);
        }
        lv_obj_add_event_cb(row, scene_open_edit_cb, LV_EVENT_CLICKED, (void *)id);

        lv_obj_t *badge = lv_obj_create(row);
        lv_obj_remove_style_all(badge);
        lv_obj_set_size(badge, 40, 40);
        lv_obj_set_style_radius(badge, 10, 0);
        lv_obj_set_style_bg_color(badge, lv_color_mix(sc[i].hue, p->bg_card, LV_OPA_20), 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_align(badge, LV_ALIGN_LEFT_MID, 0, 0);
        lv_obj_clear_flag(badge, LV_OBJ_FLAG_CLICKABLE);
        hub_ico_add(badge, sc[i].ico, sc[i].hue, 18);
        lv_obj_center(lv_obj_get_child(badge, 0));

        lv_obj_t *title = lv_label_create(row);
        lv_label_set_text(title, hub_model_scene_label(id));
        hub_style_label(title, p->t1, hub_font());
        lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
        lv_obj_set_width(title, 280);
        lv_obj_align(title, LV_ALIGN_TOP_LEFT, 52, 4);
        lv_obj_clear_flag(title, LV_OBJ_FLAG_CLICKABLE);

        char sub[80];
        const char *trig = pack ? app_zigbee_scene_trig_label((app_zb_scene_trig_t)pack->trig, zh)
                                : hub_model_scene_sub(id);
        if (pack && pack->auto_en) {
            snprintf(sub, sizeof(sub), zh ? "灯%d 传感%d 自动:%s" : "%d/%d auto:%s", n_act, n_sen,
                     trig);
        } else {
            snprintf(sub, sizeof(sub), zh ? "灯%d 传感%d 手动" : "%d/%d manual", n_act, n_sen);
        }
        lv_obj_t *subl = lv_label_create(row);
        lv_label_set_text(subl, sub);
        hub_style_label(subl, p->t3, hub_font());
        lv_label_set_long_mode(subl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(subl, 280);
        lv_obj_align(subl, LV_ALIGN_BOTTOM_LEFT, 52, -4);
        lv_obj_clear_flag(subl, LV_OBJ_FLAG_CLICKABLE);

        lv_obj_t *run = lv_btn_create(row);
        lv_obj_remove_style_all(run);
        lv_obj_set_size(run, zh ? 56 : 64, 32);
        lv_obj_set_style_radius(run, 8, 0);
        lv_obj_set_style_bg_opa(run, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(run, p->accent, 0);
        lv_obj_align(run, LV_ALIGN_RIGHT_MID, 0, 0);
        lv_obj_clear_flag(run, LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_event_cb(run, scene_run_btn_cb, LV_EVENT_CLICKED, (void *)id);
        mk(run, hub_tr("执行", "Run"), p->ink_on);
        lv_obj_center(lv_obj_get_child(run, 0));
    }
}

/** Single scene editor: automation trigger + linked Zigbee devices. */
void hub_build_scene_edit(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    hub_model_t *m = hub_model();
    bool zh = m->settings.lang_zh;
    (void)app_zigbee_scene_init();
    app_zigbee_scene_sync_map();
    s_dev_key_n = 0;
    s_level_ud_n = 0;
    s_color_ud_n = 0;
    s_ep_ud_n = 0;
    s_tgt_ud_n = 0;
    s_row_n = 0;
    s_se_thr_lbl = NULL;
    s_se_thr_row = NULL;
    s_se_thr_shown = -1;
    memset(s_se_trig_btns, 0, sizeof(s_se_trig_btns));

    const char *id = app_zigbee_scene_edit_id();
    if (!id || !id[0]) {
        id = "home";
        app_zigbee_scene_edit_set(id);
    }
    const app_zb_scene_pack_t *pack = app_zigbee_scene_find(id);

    char title[40];
    snprintf(title, sizeof(title), "%s", hub_model_scene_label(id));
    lv_obj_t *shell = hub_shell_create(parent, title, true);
    lv_obj_t *body = hub_shell_body(shell);
    s_se_body = body;

    lv_obj_t *top = lv_obj_create(body);
    lv_obj_remove_style_all(top);
    lv_obj_set_width(top, LV_PCT(100));
    lv_obj_set_height(top, 40);
    lv_obj_set_flex_flow(top, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(top, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                          LV_FLEX_ALIGN_CENTER);

    lv_obj_t *run = lv_btn_create(top);
    lv_obj_remove_style_all(run);
    lv_obj_set_size(run, zh ? 88 : 100, 34);
    lv_obj_set_style_radius(run, 8, 0);
    lv_obj_set_style_bg_opa(run, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(run, p->accent, 0);
    lv_obj_add_event_cb(run, scene_run_btn_cb, LV_EVENT_CLICKED, (void *)id);
    mk(run, hub_tr("执行", "Run"), p->ink_on);
    lv_obj_center(lv_obj_get_child(run, 0));

    bool auto_on = pack && pack->auto_en;
    lv_obj_t *atot = lv_btn_create(top);
    lv_obj_remove_style_all(atot);
    lv_obj_set_size(atot, zh ? 100 : 120, 34);
    lv_obj_set_style_radius(atot, 8, 0);
    lv_obj_set_style_bg_opa(atot, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(atot, auto_on ? p->accent : p->bg_elev, 0);
    lv_obj_add_event_cb(atot, scene_auto_cb, LV_EVENT_CLICKED, NULL);
    mk(atot, auto_on ? hub_tr("自动开", "Auto ON") : hub_tr("自动关", "Auto OFF"),
       auto_on ? p->ink_on : p->t3);
    lv_obj_center(lv_obj_get_child(atot, 0));
    s_se_auto_btn = atot;
    s_se_auto_lbl = lv_obj_get_child(atot, 0);

    s_se_content = lv_obj_create(body);
    lv_obj_remove_style_all(s_se_content);
    lv_obj_set_width(s_se_content, LV_PCT(100));
    lv_obj_set_height(s_se_content, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(s_se_content, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(s_se_content, 8, 0);
    scene_edit_fill_content(s_se_content);
}

static void scene_edit_fill_content(lv_obj_t *content)
{
    const hub_palette_t *p = hub_palette();
    bool zh = hub_model()->settings.lang_zh;
    const char *id = app_zigbee_scene_edit_id();
    const app_zb_scene_pack_t *pack = app_zigbee_scene_find(id);
    lv_obj_t *body = content; /* reuse existing builder below */

    lv_obj_t *trig_h = mk(body, hub_tr("触发", "Trigger"), p->t2);
    lv_label_set_long_mode(trig_h, LV_LABEL_LONG_DOT);
    lv_obj_set_width(trig_h, LV_PCT(100));
    lv_obj_t *trig_tip =
        mk(body, hub_tr("开/关需两个情景; 勾选门磁为源, 勾选灯为目标",
                        "Open/close = two scenes; check contact=source, lights=target"),
           p->t3);
    lv_label_set_long_mode(trig_tip, LV_LABEL_LONG_WRAP);
    lv_obj_set_width(trig_tip, LV_PCT(100));

    static const app_zb_scene_trig_t trigs[] = {
        APP_ZB_SCENE_TRIG_NONE,          APP_ZB_SCENE_TRIG_CONTACT_OPEN,
        APP_ZB_SCENE_TRIG_CONTACT_CLOSE, APP_ZB_SCENE_TRIG_MOTION_ON,
        APP_ZB_SCENE_TRIG_MOTION_OFF,    APP_ZB_SCENE_TRIG_TEMP_GT,
        APP_ZB_SCENE_TRIG_TEMP_LT,       APP_ZB_SCENE_TRIG_RH_GT,
        APP_ZB_SCENE_TRIG_RH_LT,
    };
    lv_obj_t *chips = lv_obj_create(body);
    lv_obj_remove_style_all(chips);
    lv_obj_set_width(chips, LV_PCT(100));
    lv_obj_set_height(chips, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(chips, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(chips, 6, 0);
    lv_obj_set_style_pad_column(chips, 6, 0);

    app_zb_scene_trig_t cur =
        pack ? (app_zb_scene_trig_t)pack->trig : APP_ZB_SCENE_TRIG_NONE;
    for (size_t i = 0; i < sizeof(trigs) / sizeof(trigs[0]); i++) {
        bool on = cur == trigs[i];
        lv_obj_t *c = lv_btn_create(chips);
        lv_obj_remove_style_all(c);
        lv_obj_set_height(c, 32);
        lv_obj_set_style_pad_hor(c, 8, 0);
        lv_obj_set_style_radius(c, 6, 0);
        lv_obj_set_style_bg_opa(c, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(c, on ? p->accent : p->bg_elev, 0);
        lv_obj_add_event_cb(c, scene_trig_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)trigs[i]);
        mk(c, app_zigbee_scene_trig_label(trigs[i], zh), on ? p->ink_on : p->t2);
        lv_obj_center(lv_obj_get_child(c, 0));
        if (i < sizeof(s_se_trig_btns) / sizeof(s_se_trig_btns[0])) {
            s_se_trig_btns[i] = c;
        }
    }

    /* Always create thr row; hide when trigger is not climate — avoids rebuild tear. */
    {
        lv_obj_t *thr_row = lv_obj_create(body);
        lv_obj_remove_style_all(thr_row);
        hub_apply_card(thr_row, false);
        lv_obj_set_width(thr_row, LV_PCT(100));
        lv_obj_set_height(thr_row, 44);
        lv_obj_set_style_pad_hor(thr_row, 10, 0);
        lv_obj_set_flex_flow(thr_row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(thr_row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        s_se_thr_row = thr_row;

        char thr_lbl[40];
        int16_t thr = pack ? pack->thr : 28;
        if (cur == APP_ZB_SCENE_TRIG_RH_GT || cur == APP_ZB_SCENE_TRIG_RH_LT) {
            snprintf(thr_lbl, sizeof(thr_lbl), zh ? "阈值 %d%s" : "Thr %d%s", (int)thr,
                     HUB_UNIT_RH_FULL);
        } else {
            snprintf(thr_lbl, sizeof(thr_lbl), zh ? "阈值 %d%s" : "Thr %d%s", (int)thr, HUB_UNIT_C);
        }
        s_se_thr_lbl = mk(thr_row, thr_lbl, p->t1);

        lv_obj_t *btns = lv_obj_create(thr_row);
        lv_obj_remove_style_all(btns);
        lv_obj_set_size(btns, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(btns, LV_FLEX_FLOW_ROW);
        lv_obj_set_style_pad_column(btns, 8, 0);

        lv_obj_t *m1 = lv_btn_create(btns);
        lv_obj_remove_style_all(m1);
        lv_obj_set_size(m1, 40, 30);
        lv_obj_set_style_radius(m1, 6, 0);
        lv_obj_set_style_bg_opa(m1, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(m1, p->bg_elev, 0);
        lv_obj_add_event_cb(m1, scene_thr_cb, LV_EVENT_CLICKED, (void *)(intptr_t)-1);
        mk(m1, "-", p->t1);
        lv_obj_center(lv_obj_get_child(m1, 0));

        lv_obj_t *p1 = lv_btn_create(btns);
        lv_obj_remove_style_all(p1);
        lv_obj_set_size(p1, 40, 30);
        lv_obj_set_style_radius(p1, 6, 0);
        lv_obj_set_style_bg_opa(p1, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(p1, p->bg_elev, 0);
        lv_obj_add_event_cb(p1, scene_thr_cb, LV_EVENT_CLICKED, (void *)(intptr_t)1);
        mk(p1, "+", p->t1);
        lv_obj_center(lv_obj_get_child(p1, 0));

        bool need_thr = (cur == APP_ZB_SCENE_TRIG_TEMP_GT || cur == APP_ZB_SCENE_TRIG_TEMP_LT ||
                         cur == APP_ZB_SCENE_TRIG_RH_GT || cur == APP_ZB_SCENE_TRIG_RH_LT);
        if (!need_thr) {
            lv_obj_add_flag(thr_row, LV_OBJ_FLAG_HIDDEN);
            s_se_thr_shown = 0;
        } else {
            s_se_thr_shown = 1;
        }
    }

    mk(body, hub_tr("子设备", "Devices"), p->t2);

    size_t n = 0;
    const app_zigbee_binding_t *tbl = app_zigbee_map_table(&n);
    int shown = 0;
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_binding_t *b = &tbl[i];
        if (!b->enabled || b->short_addr == 0) {
            continue;
        }
        if (b->type != HUB_W_ONOFF && b->type != HUB_W_DIMMER && b->type != HUB_W_RGB &&
            b->type != HUB_W_PLUG && b->type != HUB_W_FAN && b->type != HUB_W_CONTACT &&
            b->type != HUB_W_MOTION && b->type != HUB_W_ENV) {
            continue;
        }
        scene_dev_key_t *key = scene_dev_key_alloc((int)b->room, (int)b->slot);
        if (!key || s_row_n >= sizeof(s_rows) / sizeof(s_rows[0])) {
            break;
        }
        bool linked = app_zigbee_scene_dev_linked(id, b->room, b->slot);
        bool on = app_zigbee_scene_dev_on(id, b->room, b->slot);
        uint8_t level = app_zigbee_scene_dev_level(id, b->room, b->slot);
        uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, b->room, b->slot);
        uint8_t sat = app_zigbee_scene_dev_sat(id, b->room, b->slot);
        uint8_t ep_cur = app_zigbee_scene_dev_ep(id, b->room, b->slot);
        bool sensor = (b->type == HUB_W_CONTACT || b->type == HUB_W_MOTION || b->type == HUB_W_ENV);
        bool dimmable = (b->type == HUB_W_DIMMER || b->type == HUB_W_RGB);

        scene_row_ui_t *rui = &s_rows[s_row_n++];
        memset(rui, 0, sizeof(*rui));
        rui->key = *key;
        rui->sensor = sensor;
        rui->dimmable = dimmable;
        rui->linked_vis = linked;
        rui->on_vis = on;
        rui->extras_shown = false;

        lv_obj_t *card = lv_obj_create(body);
        lv_obj_remove_style_all(card);
        hub_apply_card(card, linked);
        lv_obj_set_width(card, LV_PCT(100));
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_set_style_pad_all(card, 8, 0);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(card, 6, 0);
        rui->card = card;

        lv_obj_t *row = lv_obj_create(card);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, 40);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);

        hub_widget_t *w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
        const char *wname = w ? (zh ? w->name : w->name_en) : hub_model_wtype_label(b->type);
        snprintf(rui->name_left, sizeof(rui->name_left), "%s %s", hub_model_room_name(b->room),
                 wname && wname[0] ? wname : hub_model_wtype_label(b->type));

        lv_obj_t *chk = lv_btn_create(row);
        lv_obj_remove_style_all(chk);
        lv_obj_set_size(chk, LV_PCT(52), 36);
        lv_obj_set_style_radius(chk, 6, 0);
        lv_obj_set_style_bg_opa(chk, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(chk, linked ? lv_color_mix(p->accent, p->bg_card, LV_OPA_30)
                                              : p->bg_elev,
                                 0);
        lv_obj_set_style_pad_hor(chk, 8, 0);
        lv_obj_add_event_cb(chk, scene_link_cb, LV_EVENT_CLICKED, key);
        char chk_txt[48];
        snprintf(chk_txt, sizeof(chk_txt), "%s %s", linked ? "[x]" : "[ ]", rui->name_left);
        lv_obj_t *cl = mk(chk, chk_txt, p->t1);
        lv_label_set_long_mode(cl, LV_LABEL_LONG_DOT);
        lv_obj_set_width(cl, LV_PCT(100));
        lv_obj_align(cl, LV_ALIGN_LEFT_MID, 0, 0);
        rui->chk = chk;
        rui->chk_lbl = cl;

        if (sensor) {
            mk(row, hub_tr("触发源", "Source"), p->t3);
        } else {
            lv_obj_t *pair = lv_obj_create(row);
            lv_obj_remove_style_all(pair);
            lv_obj_set_size(pair, LV_SIZE_CONTENT, 32);
            lv_obj_set_flex_flow(pair, LV_FLEX_FLOW_ROW);
            lv_obj_set_style_pad_column(pair, 4, 0);

            scene_tgt_ud_t *u_on = scene_tgt_ud_alloc(b->room, b->slot, true);
            scene_tgt_ud_t *u_off = scene_tgt_ud_alloc(b->room, b->slot, false);
            if (u_on) {
                lv_obj_t *bon = lv_btn_create(pair);
                lv_obj_remove_style_all(bon);
                lv_obj_set_size(bon, 40, 32);
                lv_obj_set_style_radius(bon, 6, 0);
                lv_obj_set_style_bg_opa(bon, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(bon, on ? p->accent : p->bg_elev, 0);
                lv_obj_add_event_cb(bon, scene_target_cb, LV_EVENT_CLICKED, u_on);
                mk(bon, hub_tr("开", "ON"), on ? p->ink_on : p->t2);
                lv_obj_center(lv_obj_get_child(bon, 0));
                rui->tgt_on = bon;
                rui->tgt_on_lbl = lv_obj_get_child(bon, 0);
            }
            if (u_off) {
                lv_obj_t *boff = lv_btn_create(pair);
                lv_obj_remove_style_all(boff);
                lv_obj_set_size(boff, 40, 32);
                lv_obj_set_style_radius(boff, 6, 0);
                lv_obj_set_style_bg_opa(boff, LV_OPA_COVER, 0);
                lv_obj_set_style_bg_color(boff, !on ? p->accent : p->bg_elev, 0);
                lv_obj_add_event_cb(boff, scene_target_cb, LV_EVENT_CLICKED, u_off);
                mk(boff, hub_tr("关", "OFF"), !on ? p->ink_on : p->t2);
                lv_obj_center(lv_obj_get_child(boff, 0));
                rui->tgt_off = boff;
                rui->tgt_off_lbl = lv_obj_get_child(boff, 0);
            }
        }

        /* Always build extras; hide when unlinked — link tap paints, no tear. */
        bool need_extras = !sensor && (dimmable || b->type == HUB_W_RGB);
        const app_zigbee_dev_t *gd = (!sensor) ? scene_find_gw_dev(b->short_addr) : NULL;
        if (gd && gd->ep_count > 1) {
            need_extras = true;
        }
        if (need_extras) {
            lv_obj_t *extras = lv_obj_create(card);
            lv_obj_remove_style_all(extras);
            lv_obj_set_width(extras, LV_PCT(100));
            lv_obj_set_height(extras, LV_SIZE_CONTENT);
            lv_obj_set_flex_flow(extras, LV_FLEX_FLOW_COLUMN);
            lv_obj_set_style_pad_row(extras, 6, 0);
            rui->extras = extras;
            rui->extras_shown = linked;
            if (!linked) {
                lv_obj_add_flag(extras, LV_OBJ_FLAG_HIDDEN);
            }

            if (dimmable) {
                lv_obj_t *lvrow = lv_obj_create(extras);
                lv_obj_remove_style_all(lvrow);
                lv_obj_set_width(lvrow, LV_PCT(100));
                lv_obj_set_height(lvrow, 34);
                lv_obj_set_flex_flow(lvrow, LV_FLEX_FLOW_ROW);
                lv_obj_set_flex_align(lvrow, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                                      LV_FLEX_ALIGN_CENTER);
                lv_obj_set_style_pad_column(lvrow, 6, 0);

                char lb[24];
                snprintf(lb, sizeof(lb), zh ? "亮度%d%%" : "Lvl %d%%", (int)level);
                rui->lvl_lbl = mk(lvrow, lb, p->t2);

                scene_level_ud_t *udm = scene_level_ud_alloc(b->room, b->slot, -5);
                scene_level_ud_t *udp = scene_level_ud_alloc(b->room, b->slot, 5);
                if (udm) {
                    lv_obj_t *bm = lv_btn_create(lvrow);
                    lv_obj_remove_style_all(bm);
                    lv_obj_set_size(bm, 36, 28);
                    lv_obj_set_style_radius(bm, 6, 0);
                    lv_obj_set_style_bg_opa(bm, LV_OPA_COVER, 0);
                    lv_obj_set_style_bg_color(bm, p->bg_elev, 0);
                    lv_obj_add_event_cb(bm, scene_level_step_cb, LV_EVENT_CLICKED, udm);
                    mk(bm, "-", p->t1);
                    lv_obj_center(lv_obj_get_child(bm, 0));
                }
                if (udp) {
                    lv_obj_t *bp = lv_btn_create(lvrow);
                    lv_obj_remove_style_all(bp);
                    lv_obj_set_size(bp, 36, 28);
                    lv_obj_set_style_radius(bp, 6, 0);
                    lv_obj_set_style_bg_opa(bp, LV_OPA_COVER, 0);
                    lv_obj_set_style_bg_color(bp, p->bg_elev, 0);
                    lv_obj_add_event_cb(bp, scene_level_step_cb, LV_EVENT_CLICKED, udp);
                    mk(bp, "+", p->t1);
                    lv_obj_center(lv_obj_get_child(bp, 0));
                }
            }

            if (b->type == HUB_W_RGB) {
                lv_obj_t *crow = lv_obj_create(extras);
                lv_obj_remove_style_all(crow);
                lv_obj_set_width(crow, LV_PCT(100));
                lv_obj_set_height(crow, LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(crow, LV_FLEX_FLOW_ROW_WRAP);
                lv_obj_set_style_pad_row(crow, 4, 0);
                lv_obj_set_style_pad_column(crow, 6, 0);

                struct {
                    const char *zh;
                    const char *en;
                    int deg;
                    uint8_t sat;
                } cols[] = {
                    { "暗棕", "Brown", 30, 70 }, { "暖白", "Warm", 40, 30 },
                    { "红", "Red", 0, 100 },     { "绿", "Green", 120, 100 },
                    { "蓝", "Blue", 240, 100 },
                };
                for (size_t ci = 0; ci < sizeof(cols) / sizeof(cols[0]); ci++) {
                    scene_color_ud_t *cu =
                        scene_color_ud_alloc(b->room, b->slot, cols[ci].deg, cols[ci].sat);
                    if (!cu) {
                        break;
                    }
                    uint8_t cq = app_zigbee_scene_hue_deg_to_q(cols[ci].deg);
                    bool sel = (cq == hue_q && cols[ci].sat == sat);
                    lv_obj_t *cb = lv_btn_create(crow);
                    lv_obj_remove_style_all(cb);
                    lv_obj_set_height(cb, 28);
                    lv_obj_set_style_pad_hor(cb, 8, 0);
                    lv_obj_set_style_radius(cb, 6, 0);
                    lv_obj_set_style_bg_opa(cb, LV_OPA_COVER, 0);
                    lv_obj_set_style_bg_color(cb, sel ? p->accent : p->bg_elev, 0);
                    lv_obj_add_event_cb(cb, scene_color_cb, LV_EVENT_CLICKED, cu);
                    mk(cb, hub_tr(cols[ci].zh, cols[ci].en), sel ? p->ink_on : p->t2);
                    lv_obj_center(lv_obj_get_child(cb, 0));
                    if (rui->n_color < 5) {
                        rui->color_btns[rui->n_color] = cb;
                        rui->color_hue_q[rui->n_color] = cq;
                        rui->color_sat[rui->n_color] = cols[ci].sat;
                        rui->n_color++;
                    }
                }
            }

            if (gd && gd->ep_count > 1) {
                lv_obj_t *erow = lv_obj_create(extras);
                lv_obj_remove_style_all(erow);
                lv_obj_set_width(erow, LV_PCT(100));
                lv_obj_set_height(erow, LV_SIZE_CONTENT);
                lv_obj_set_flex_flow(erow, LV_FLEX_FLOW_ROW_WRAP);
                lv_obj_set_style_pad_column(erow, 6, 0);
                lv_obj_set_style_pad_row(erow, 4, 0);
                mk(erow, hub_tr("端点", "EP"), p->t3);

                scene_ep_ud_t *e0 = scene_ep_ud_alloc(b->room, b->slot, 0);
                if (e0) {
                    lv_obj_t *eb = lv_btn_create(erow);
                    lv_obj_remove_style_all(eb);
                    lv_obj_set_height(eb, 28);
                    lv_obj_set_style_pad_hor(eb, 8, 0);
                    lv_obj_set_style_radius(eb, 6, 0);
                    lv_obj_set_style_bg_opa(eb, LV_OPA_COVER, 0);
                    lv_obj_set_style_bg_color(eb, ep_cur == 0 ? p->accent : p->bg_elev, 0);
                    lv_obj_add_event_cb(eb, scene_ep_cb, LV_EVENT_CLICKED, e0);
                    mk(eb, hub_tr("全部", "All"), ep_cur == 0 ? p->ink_on : p->t2);
                    lv_obj_center(lv_obj_get_child(eb, 0));
                    rui->ep_btns[rui->n_ep] = eb;
                    rui->ep_vals[rui->n_ep] = 0;
                    rui->n_ep++;
                }
                for (uint8_t ei = 0; ei < gd->ep_count && ei < APP_ZB_EP_MAX; ei++) {
                    uint8_t epv = gd->eps[ei] ? gd->eps[ei] : (uint8_t)(ei + 1);
                    scene_ep_ud_t *eu = scene_ep_ud_alloc(b->room, b->slot, epv);
                    if (!eu || rui->n_ep >= sizeof(rui->ep_btns) / sizeof(rui->ep_btns[0])) {
                        break;
                    }
                    char et[8];
                    snprintf(et, sizeof(et), "%u", (unsigned)epv);
                    lv_obj_t *eb = lv_btn_create(erow);
                    lv_obj_remove_style_all(eb);
                    lv_obj_set_size(eb, 36, 28);
                    lv_obj_set_style_radius(eb, 6, 0);
                    lv_obj_set_style_bg_opa(eb, LV_OPA_COVER, 0);
                    lv_obj_set_style_bg_color(eb, ep_cur == epv ? p->accent : p->bg_elev, 0);
                    lv_obj_add_event_cb(eb, scene_ep_cb, LV_EVENT_CLICKED, eu);
                    mk(eb, et, ep_cur == epv ? p->ink_on : p->t2);
                    lv_obj_center(lv_obj_get_child(eb, 0));
                    rui->ep_btns[rui->n_ep] = eb;
                    rui->ep_vals[rui->n_ep] = epv;
                    rui->n_ep++;
                }
            }
        }
        shown++;
    }
    if (shown == 0) {
        lv_obj_t *empty =
            mk(body, hub_tr("暂无绑定设备,请先组网", "No bound devices — join first"), p->t3);
        lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
        lv_obj_set_width(empty, LV_PCT(100));
    }
}

/** TplEnergy — Today kWh + category bars. */
void hub_build_energy(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    hub_model_t *m = hub_model();
    lv_obj_t *shell = hub_shell_create(parent, hub_tr("能耗", "Energy"), true);
    lv_obj_t *body = hub_shell_body(shell);
    hub_shell_set_dots(shell, 4, 3);

    lv_obj_t *hero = lv_obj_create(body);
    lv_obj_remove_style_all(hero);
    hub_apply_card(hero, false);
    theme_card_chrome(hero, false);
    lv_obj_set_width(hero, LV_PCT(100));
    lv_obj_set_height(hero, 110);
    lv_obj_set_style_pad_all(hero, 14, 0);
    mk(hero, hub_tr("今日用电", "Today"), p->t3);
    lv_obj_align(lv_obj_get_child(hero, 0), LV_ALIGN_TOP_LEFT, 0, 0);

    double today = 12.0 + (double)m->power_kw * 2.1;
    char kwh[24];
    snprintf(kwh, sizeof(kwh), "%.1f", today);
    lv_obj_t *big = lv_label_create(hero);
    lv_label_set_text(big, kwh);
    hub_style_label(big, p->t1, hub_font_clock());
    lv_obj_align(big, LV_ALIGN_LEFT_MID, 0, 4);
    lv_obj_t *unit = lv_label_create(hero);
    lv_label_set_text(unit, "kWh");
    hub_style_label(unit, p->t3, hub_font());
    lv_obj_align_to(unit, big, LV_ALIGN_OUT_RIGHT_BOTTOM, 8, -4);

    char meta[80];
    snprintf(meta, sizeof(meta), hub_tr("峰值 %.1f kW · 室内 %.1f° · RH %d%%",
                                       "Peak %.1f kW · Indoor %.1f° · RH %d%%"),
             (double)m->power_kw, (double)m->indoor_c, m->rh);
    lv_obj_t *meta_l = lv_label_create(hero);
    lv_label_set_text(meta_l, meta);
    hub_style_label(meta_l, p->t3, hub_font());
    lv_obj_align(meta_l, LV_ALIGN_BOTTOM_LEFT, 0, 0);

    struct {
        const char *zh;
        const char *en;
        int pct;
        lv_color_t hue;
    } bars[] = {
        { "照明", "Lighting", 28, LV_COLOR_MAKE(234, 179, 8) },
        { "温控", "Climate", 46, LV_COLOR_MAKE(34, 211, 238) },
        { "插座", "Outlets", 18, LV_COLOR_MAKE(129, 140, 248) },
        { "其他", "Other", 8, LV_COLOR_MAKE(125, 135, 146) },
    };
    for (int i = 0; i < 4; i++) {
        lv_obj_t *row = lv_obj_create(body);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, 36);
        lv_obj_clear_flag(row, LV_OBJ_FLAG_SCROLLABLE);

        mk(row, hub_tr(bars[i].zh, bars[i].en), p->t1);
        lv_obj_align(lv_obj_get_child(row, 0), LV_ALIGN_TOP_LEFT, 0, 0);
        char pct[8];
        snprintf(pct, sizeof(pct), "%d%%", bars[i].pct);
        mk(row, pct, p->t3);
        lv_obj_align(lv_obj_get_child(row, 1), LV_ALIGN_TOP_RIGHT, 0, 0);

        lv_obj_t *rail = lv_obj_create(row);
        lv_obj_remove_style_all(rail);
        lv_obj_set_size(rail, LV_PCT(100), 8);
        lv_obj_set_style_radius(rail, (p->radius == 0) ? 0 : 2, 0);
        lv_obj_set_style_bg_color(rail, p->bg_elev, 0);
        lv_obj_set_style_bg_opa(rail, LV_OPA_COVER, 0);
        lv_obj_align(rail, LV_ALIGN_BOTTOM_MID, 0, 0);

        lv_obj_t *fill = lv_obj_create(rail);
        lv_obj_remove_style_all(fill);
        lv_obj_set_height(fill, LV_PCT(100));
        lv_obj_set_width(fill, LV_PCT(bars[i].pct));
        lv_obj_set_style_radius(fill, (p->radius == 0) ? 0 : 2, 0);
        lv_obj_set_style_bg_color(fill, bars[i].hue, 0);
        lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
        lv_obj_align(fill, LV_ALIGN_LEFT_MID, 0, 0);
    }

    lv_obj_t *tip = lv_btn_create(body);
    lv_obj_remove_style_all(tip);
    hub_apply_card(tip, false);
    theme_card_chrome(tip, false);
    lv_obj_set_width(tip, LV_PCT(100));
    lv_obj_set_height(tip, 44);
    lv_obj_add_event_cb(tip, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_GATEWAY);
    mk(tip, hub_tr("查看计量总线 →", "Metering bus →"), p->t1);
    lv_obj_center(lv_obj_get_child(tip, 0));
}

/** Zigbee gateway / join page (product path). */
void hub_build_gateway(lv_obj_t *parent)
{
    hub_build_zigbee(parent);
}

/** Live Zigbee binding table. */
void hub_build_points(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    lv_obj_t *shell = hub_shell_create(parent, hub_tr("Zigbee 点表", "Zigbee points"), true);
    lv_obj_t *body = hub_shell_body(shell);

    size_t n = 0;
    const app_zigbee_binding_t *tbl = app_zigbee_map_table(&n);
    if (n == 0 || !tbl) {
        mk(body, hub_tr("暂无绑定 — 请先组网", "No bindings — join first"), p->t3);
        lv_obj_t *go = lv_btn_create(body);
        lv_obj_remove_style_all(go);
        hub_apply_card(go, true);
        theme_card_chrome(go, true);
        lv_obj_set_width(go, LV_PCT(100));
        lv_obj_set_height(go, 44);
        lv_obj_add_event_cb(go, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_GATEWAY);
        mk(go, hub_tr("去 Zigbee 组网 →", "Zigbee join →"), p->ink_on);
        lv_obj_center(lv_obj_get_child(go, 0));
        return;
    }
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_binding_t *b = &tbl[i];
        lv_obj_t *row = lv_obj_create(body);
        lv_obj_remove_style_all(row);
        hub_apply_card(row, false);
        theme_card_chrome(row, false);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, 44);
        lv_obj_set_style_pad_hor(row, 10, 0);

        char left[40];
        snprintf(left, sizeof(left), "%s · %s", hub_model_room_name(b->room),
                 hub_model_wtype_label(b->type));
        mk(row, left, p->t1);
        lv_obj_align(lv_obj_get_child(row, 0), LV_ALIGN_LEFT_MID, 0, 0);
        char right[32];
        snprintf(right, sizeof(right), "0x%04X/%u", b->short_addr, (unsigned)b->endpoint);
        mk(row, right, p->t3);
        lv_obj_align(lv_obj_get_child(row, 1), LV_ALIGN_RIGHT_MID, 0, 0);
    }
}

/** FE TplMinimalHome — clock top, 2×2 SceneBtn pinned to bottom (absolute layout). */
void hub_build_standby(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    hub_model_t *m = hub_model();
    bool zen = p->radius == 0;

    /* Fixed 480 canvas — avoid flex-grow pushing the grid off-screen. */
    lv_obj_t *root = lv_obj_create(parent);
    lv_obj_remove_style_all(root);
    lv_obj_set_size(root, 480, 480);
    lv_obj_set_style_bg_color(root, p->bg_deep, 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_clear_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(root, LV_OBJ_FLAG_CLICKABLE);
    /* Return to previous page (e.g. settings preview) when possible. */
    lv_obj_add_event_cb(root, back_cb, LV_EVENT_CLICKED, NULL);

    /* Top: clock + caption + climate (FE padding 36/24) */
    lv_obj_t *clk = hub_clock_label(root, p->t1, hub_font_clock_lg());
    lv_obj_set_style_text_letter_space(clk, -2, 0);
    lv_obj_align(clk, LV_ALIGN_TOP_LEFT, 24, 32);
    lv_obj_clear_flag(clk, LV_OBJ_FLAG_CLICKABLE);

    char sub[72];
    snprintf(sub, sizeof(sub), "%s · %s",
             hub_tr("低功耗待机", "Low-power"),
             hub_model_scene_label(m->active_scene));
    lv_obj_t *cap = mk(root, sub, p->t3);
    lv_obj_align_to(cap, clk, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 6);
    lv_obj_clear_flag(cap, LV_OBJ_FLAG_CLICKABLE);

    /*
     * Indoor temp / RH — clock digits + hub_font units (° / %RH).
     * Full-string hub_font was ~14px and hard to read on standby.
     */
    hub_climate_offset_init();
    const bool clim_ok = hub_climate_ui_available();
    char tnum[12], rnum[12];
    if (clim_ok) {
        snprintf(tnum, sizeof(tnum), "%.1f", (double)hub_climate_display_temp_c());
        snprintf(rnum, sizeof(rnum), "%d", hub_climate_display_rh());
    } else {
        snprintf(tnum, sizeof(tnum), "--");
        snprintf(rnum, sizeof(rnum), "--");
    }
    lv_obj_t *clim_row = lv_obj_create(root);
    lv_obj_remove_style_all(clim_row);
    lv_obj_set_size(clim_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(clim_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(clim_row, 12, 0);
    lv_obj_set_flex_align(clim_row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_clear_flag(clim_row, LV_OBJ_FLAG_CLICKABLE);

    lv_obj_t *tpair = lv_obj_create(clim_row);
    lv_obj_remove_style_all(tpair);
    lv_obj_set_size(tpair, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(tpair, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(tpair, 2, 0);
    lv_obj_set_flex_align(tpair, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *tv = mk(tpair, tnum, clim_ok ? p->t1 : p->t3);
    lv_obj_set_style_text_font(tv, hub_font_clock(), 0);
    lv_obj_t *tu = mk(tpair, HUB_UNIT_C, clim_ok ? p->t1 : p->t3);
    lv_obj_set_style_text_font(tu, hub_font(), 0);

    lv_obj_t *sep = mk(clim_row, "/", p->t3);
    lv_obj_set_style_text_font(sep, hub_font_clock(), 0);

    lv_obj_t *rpair = lv_obj_create(clim_row);
    lv_obj_remove_style_all(rpair);
    lv_obj_set_size(rpair, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(rpair, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(rpair, 2, 0);
    lv_obj_set_flex_align(rpair, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER);
    lv_obj_t *rv = mk(rpair, rnum, clim_ok ? p->t1 : p->t3);
    lv_obj_set_style_text_font(rv, hub_font_clock(), 0);
    lv_obj_t *ru = mk(rpair, HUB_UNIT_RH_FULL, clim_ok ? p->t1 : p->t3);
    lv_obj_set_style_text_font(ru, hub_font(), 0);

    lv_obj_align_to(clim_row, cap, LV_ALIGN_OUT_BOTTOM_LEFT, 0, 10);

    /*
     * Bottom 2×2 pinned to canvas (slightly taller cells for +3 type).
     * Absolute layout — flex-grow spacer previously pushed this grid off-screen
     * so visual coords and touch hit-tests no longer matched.
     */
    const lv_coord_t cell_w = 218;
    const lv_coord_t cell_h = 108;
    const lv_coord_t gap = 8;
    const lv_coord_t grid_w = cell_w * 2 + gap; /* 444 = 480 - 18*2 */
    const lv_coord_t grid_h = cell_h * 2 + gap;
    lv_obj_t *grid = lv_obj_create(root);
    lv_obj_remove_style_all(grid);
    lv_obj_set_size(grid, grid_w, grid_h);
    lv_obj_align(grid, LV_ALIGN_BOTTOM_MID, 0, -18);
    lv_obj_clear_flag(grid, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(grid, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

    static const struct {
        const char *id;
        hub_ico_t ico;
        const char *title_zh;
        const char *title_en;
        const char *sub_zh;
        const char *sub_en;
        int hue_kind;
    } cells[] = {
        { "alloff", HUB_ICO_POWER, "全部关闭", "All off", "广播", "Broadcast", 0 },
        { "home", HUB_ICO_HOME, "舒适", "Comfort", "空调+灯", "AC + lights", 1 },
        { "away", HUB_ICO_SHIELD, "离家", "Away", "安防", "Security", 2 },
        { "bus", HUB_ICO_BUS, "总线", "Bus", "协议", "Protocols", 3 },
    };

    for (int i = 0; i < 4; i++) {
        lv_color_t hue = p->t2;
        if (cells[i].hue_kind == 1) {
            hue = p->accent;
        } else if (cells[i].hue_kind == 2) {
            hue = p->warm;
        } else if (cells[i].hue_kind == 3) {
            hue = p->cool;
        }

        const lv_coord_t x = (i % 2) * (cell_w + gap);
        const lv_coord_t y = (i / 2) * (cell_h + gap);

        lv_obj_t *btn = lv_btn_create(grid);
        lv_obj_remove_style_all(btn);
        lv_obj_set_pos(btn, x, y);
        lv_obj_set_size(btn, cell_w, cell_h);
        lv_obj_set_style_radius(btn, zen ? 0 : 12, 0);
        lv_obj_set_style_bg_color(btn, p->bg_card, 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(btn, 1, 0);
        lv_obj_set_style_border_color(btn, p->line, 0);
        lv_obj_set_style_pad_all(btn, 12, 0);
        lv_obj_set_flex_flow(btn, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(btn, 8, 0);
        lv_obj_set_flex_align(btn, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
        lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_EVENT_BUBBLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        if (strcmp(cells[i].id, "bus") == 0) {
            lv_obj_add_event_cb(btn, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_GATEWAY);
        } else {
            lv_obj_add_event_cb(btn, scene_cb, LV_EVENT_CLICKED, (void *)cells[i].id);
        }

        /* FE SceneBtn: 36 badge above title/sub; children not clickable → hit btn */
        hub_ico_badge(btn, cells[i].ico, hue, 36, 18);

        lv_obj_t *col = lv_obj_create(btn);
        lv_obj_remove_style_all(col);
        lv_obj_set_width(col, LV_PCT(100));
        lv_obj_set_height(col, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_row(col, 2, 0);
        lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE);
        mk(col, hub_tr(cells[i].title_zh, cells[i].title_en), p->t1);
        mk(col, hub_tr(cells[i].sub_zh, cells[i].sub_en), p->t3);
    }
}
