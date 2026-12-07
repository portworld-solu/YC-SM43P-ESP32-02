/**
 * @file hub_zb_ui.c
 * @brief Zigbee join UI + home visible-room helper.
 *
 * Join page layout (480×480 shell body):
 *   status card → action row → join banner → device cards → assign panel
 * Multi-EP devices share one card with per-gang chips.
 */
#include "hub_zb_ui.h"

#include "hub_ui.h"
#include "hub_theme.h"
#include "hub_font.h"
#include "hub_model.h"
#include "hub_icons.h"
#include "hub_i18n.h"

#include "app_bus_bridge.h"
#include "app_zigbee_gw.h"
#include "app_zigbee_map.h"

#include "sdkconfig.h"

#include <stdio.h>
#include <string.h>
#include <stdint.h>

#ifndef CONFIG_APP_ENABLE_ZIGBEE_GW
#define CONFIG_APP_ENABLE_ZIGBEE_GW 0
#endif

typedef struct {
    uint16_t addr;
    uint8_t ep; /**< 0 = all gangs; else single EP */
} zb_dev_ud_t;

#define ZB_UD_MAX (APP_ZB_DEV_MAX * (APP_ZB_EP_MAX + 2))

static zb_dev_ud_t s_ud[ZB_UD_MAX];
static int s_ud_n;
static uint16_t s_pick_addr;
static uint8_t s_pick_ep;
static hub_wtype_t s_pick_type = HUB_W_TYPE_COUNT; /**< TYPE_COUNT = auto */
static lv_timer_t *s_poll;
static size_t s_last_count;
static lv_obj_t *s_win_lbl;
static lv_obj_t *s_win_bar; /**< join countdown banner card */

static void style_card(lv_obj_t *obj, bool active)
{
    hub_apply_card(obj, active);
    theme_card_chrome(obj, active);
}

static lv_obj_t *mk_lbl(lv_obj_t *par, const char *txt, lv_color_t c)
{
    lv_obj_t *l = lv_label_create(par);
    lv_label_set_text(l, txt ? txt : "");
    hub_style_label(l, c, hub_font());
    return l;
}

static lv_obj_t *mk_lbl_sm(lv_obj_t *par, const char *txt, lv_color_t c)
{
    lv_obj_t *l = lv_label_create(par);
    lv_label_set_text(l, txt ? txt : "");
    hub_style_label(l, c, hub_font_small());
    return l;
}

static lv_obj_t *mk_tool_btn(lv_obj_t *row, const char *txt, bool primary, lv_event_cb_t cb)
{
    const hub_palette_t *p = hub_palette();
    lv_obj_t *b = lv_btn_create(row);
    lv_obj_remove_style_all(b);
    style_card(b, primary);
    lv_obj_set_flex_grow(b, 1);
    lv_obj_set_height(b, LV_PCT(100));
    if (cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, NULL);
    }
    mk_lbl(b, txt, primary ? p->ink_on : p->accent);
    lv_obj_center(lv_obj_get_child(b, 0));
    return b;
}

static zb_dev_ud_t *ud_push(uint16_t addr, uint8_t ep)
{
    if (s_ud_n >= ZB_UD_MAX) {
        return NULL;
    }
    zb_dev_ud_t *ud = &s_ud[s_ud_n++];
    ud->addr = addr;
    ud->ep = ep;
    return ud;
}

static void go_gateway_cb(lv_event_t *e)
{
    (void)e;
    hub_ui_go(HUB_ROUTE_GATEWAY);
}

static void home_room_cb(lv_event_t *e)
{
    int idx = (int)(uintptr_t)lv_event_get_user_data(e);
    hub_model_set_room(idx);
    hub_ui_go(HUB_ROUTE_ROOM);
}

void hub_home_fill_visible_rooms(lv_obj_t *grid)
{
    if (!grid) {
        return;
    }
    const hub_palette_t *p = hub_palette();
    int rooms[HUB_ROOM_COUNT];
    int n = hub_model_visible_rooms(rooms);

    if (n == 0) {
        lv_obj_t *cta = lv_btn_create(grid);
        lv_obj_remove_style_all(cta);
        style_card(cta, true);
        lv_obj_set_grid_cell(cta, LV_GRID_ALIGN_STRETCH, 0, 2, LV_GRID_ALIGN_STRETCH, 0, 2);
        lv_obj_set_flex_flow(cta, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(cta, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(cta, go_gateway_cb, LV_EVENT_CLICKED, NULL);
        hub_ico_add(cta, HUB_ICO_BUS, p->accent, 28);
        mk_lbl(cta, hub_tr("暂无 Zigbee 设备", "No Zigbee devices"), p->t1);
        mk_lbl(cta, hub_tr("点此搜索组网", "Tap to join network"), p->t3);
        return;
    }

    for (int i = 0; i < n && i < 4; i++) {
        int r = rooms[i];
        bool on = hub_model_room_active(r);
        lv_obj_t *b = lv_btn_create(grid);
        lv_obj_remove_style_all(b);
        style_card(b, on);
        lv_obj_set_grid_cell(b, LV_GRID_ALIGN_STRETCH, i % 2, 1, LV_GRID_ALIGN_STRETCH, i / 2, 1);
        lv_obj_set_style_border_side(b, LV_BORDER_SIDE_LEFT, 0);
        lv_obj_set_style_border_width(b, 3, 0);
        lv_obj_set_style_border_color(b, on ? p->accent : p->line, 0);
        lv_obj_set_flex_flow(b, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(b, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_add_event_cb(b, home_room_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)r);
        hub_ico_add(b, hub_ico_for_room(r), p->accent, 24);
        mk_lbl(b, hub_model_room_name(r), p->t1);
        char pts[28];
        snprintf(pts, sizeof(pts), "%d %s", hub_model_enabled_widget_count(r),
                 hub_tr("台设备", "devices"));
        mk_lbl(b, pts, on ? p->on : p->t3);
    }
}

#if CONFIG_APP_ENABLE_ZIGBEE_GW

static void permit_cb(lv_event_t *e)
{
    (void)e;
    (void)app_bus_bridge_permit_join(120);
    hub_model_toast(hub_tr("开窗120s：关知易棒→灯具出厂复位→贴面板",
                          "Permit 120s: power off Zhiyi stick, factory-reset bulb, hold near"));
}

static void dev_on_cb(lv_event_t *e)
{
    zb_dev_ud_t *ud = (zb_dev_ud_t *)lv_event_get_user_data(e);
    if (ud && ud->addr) {
        (void)app_bus_bridge_ctrl_onoff(ud->addr, ud->ep, 1);
    }
}

static void dev_off_cb(lv_event_t *e)
{
    zb_dev_ud_t *ud = (zb_dev_ud_t *)lv_event_get_user_data(e);
    if (ud && ud->addr) {
        (void)app_bus_bridge_ctrl_onoff(ud->addr, ud->ep, 0);
    }
}

static void dev_toggle_cb(lv_event_t *e)
{
    zb_dev_ud_t *ud = (zb_dev_ud_t *)lv_event_get_user_data(e);
    if (ud && ud->addr) {
        (void)app_bus_bridge_ctrl_onoff(ud->addr, ud->ep, 2);
    }
}

static void refresh_cb(lv_event_t *e)
{
    (void)e;
    /* Queue prune/scan only — do_discover posts one coalesced soft refresh.
     * Immediate hub_ui_refresh here + worker refresh = tear storm. */
    (void)app_bus_bridge_discover();
    hub_model_toast(hub_tr("正在刷新设备列表…", "Refreshing device list…"));
}

static void assign_room_cb(lv_event_t *e)
{
    int room = (int)(uintptr_t)lv_event_get_user_data(e);
    if (s_pick_addr == 0) {
        return;
    }
    esp_err_t err = app_bus_bridge_bind_device_as(s_pick_addr, 0, room, s_pick_type);
    if (err == ESP_OK) {
        char msg[40];
        snprintf(msg, sizeof(msg), hub_tr("已加入%s", "Added to %s"), hub_model_room_name(room));
        hub_model_toast(msg);
        /* map NVS deferred off LVGL — single navigate rebuild, no extra refresh. */
        hub_model_set_room(room);
        s_pick_addr = 0;
        hub_ui_go(HUB_ROUTE_ROOM);
    } else {
        hub_model_toast(hub_tr("分配失败", "Assign failed"));
    }
}

static void pick_type_cb(lv_event_t *e)
{
    hub_wtype_t t = (hub_wtype_t)(uintptr_t)lv_event_get_user_data(e);
    s_pick_type = t;
    hub_ui_refresh();
}

static void pick_dev_cb(lv_event_t *e)
{
    zb_dev_ud_t *ud = (zb_dev_ud_t *)lv_event_get_user_data(e);
    if (!ud) {
        return;
    }
    s_pick_addr = ud->addr;
    s_pick_ep = 0;
    hub_ui_refresh();
}

static lv_obj_t *mk_chip(lv_obj_t *row, const char *txt, bool on, zb_dev_ud_t *ud, lv_event_cb_t cb)
{
    const hub_palette_t *p = hub_palette();
    lv_obj_t *b = lv_btn_create(row);
    lv_obj_remove_style_all(b);
    style_card(b, on);
    lv_obj_set_height(b, LV_PCT(100));
    lv_obj_set_style_pad_hor(b, 8, 0);
    if (ud && cb) {
        lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, ud);
    }
    mk_lbl_sm(b, txt, on ? p->ink_on : p->accent);
    lv_obj_center(lv_obj_get_child(b, 0));
    return b;
}

static void show_assign_panel(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    static const hub_wtype_t k_types[] = {
        HUB_W_TYPE_COUNT, HUB_W_ONOFF,   HUB_W_DIMMER, HUB_W_RGB,     HUB_W_PLUG,
        HUB_W_CONTACT,    HUB_W_MOTION,  HUB_W_ENV,
    };

    lv_obj_t *panel = lv_obj_create(parent);
    lv_obj_remove_style_all(panel);
    style_card(panel, true);
    lv_obj_set_width(panel, LV_PCT(100));
    lv_obj_set_height(panel, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_all(panel, 10, 0);
    lv_obj_set_style_pad_row(panel, 8, 0);
    lv_obj_set_style_border_side(panel, LV_BORDER_SIDE_LEFT, 0);
    lv_obj_set_style_border_width(panel, 3, 0);
    lv_obj_set_style_border_color(panel, p->accent, 0);

    char head[56];
    snprintf(head, sizeof(head), hub_tr("分配 0x%04X", "Assign 0x%04X"), s_pick_addr);
    mk_lbl(panel, head, p->t1);
    mk_lbl_sm(panel, hub_tr("① 控件类型  →  ② 房间", "① Widget type  →  ② Room"), p->t3);

    /* Type chips — wrap row */
    lv_obj_t *types = lv_obj_create(panel);
    lv_obj_remove_style_all(types);
    lv_obj_set_width(types, LV_PCT(100));
    lv_obj_set_height(types, LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(types, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(types, 6, 0);
    lv_obj_set_style_pad_column(types, 6, 0);

    for (size_t i = 0; i < sizeof(k_types) / sizeof(k_types[0]); i++) {
        hub_wtype_t t = k_types[i];
        bool sel = (s_pick_type == t);
        lv_obj_t *b = lv_btn_create(types);
        lv_obj_remove_style_all(b);
        style_card(b, sel);
        lv_obj_set_size(b, 80, 36);
        lv_obj_add_event_cb(b, pick_type_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)t);
        const char *lab =
            (t == HUB_W_TYPE_COUNT) ? hub_tr("自动", "Auto") : hub_model_wtype_label(t);
        mk_lbl_sm(b, lab, sel ? p->ink_on : p->t1);
        lv_obj_center(lv_obj_get_child(b, 0));
    }

    /* Room buttons */
    lv_obj_t *rooms = lv_obj_create(panel);
    lv_obj_remove_style_all(rooms);
    lv_obj_set_width(rooms, LV_PCT(100));
    lv_obj_set_height(rooms, 44);
    lv_obj_set_flex_flow(rooms, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(rooms, 6, 0);

    for (int i = 0; i < HUB_ROOM_COUNT; i++) {
        lv_obj_t *b = lv_btn_create(rooms);
        lv_obj_remove_style_all(b);
        style_card(b, false);
        lv_obj_set_flex_grow(b, 1);
        lv_obj_set_height(b, LV_PCT(100));
        lv_obj_add_event_cb(b, assign_room_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)i);
        mk_lbl(b, hub_model_room_name(i), p->accent);
        lv_obj_center(lv_obj_get_child(b, 0));
    }
}

static void fill_device_list(lv_obj_t *body)
{
    const hub_palette_t *p = hub_palette();
    s_ud_n = 0;
    size_t n = app_zigbee_gw_device_count();
    if (n == 0) {
        lv_obj_t *empty = lv_obj_create(body);
        lv_obj_remove_style_all(empty);
        style_card(empty, false);
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_height(empty, 72);
        lv_obj_set_flex_flow(empty, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(empty, 12, 0);
        mk_lbl(empty, hub_tr("暂无设备", "No devices yet"), p->t2);
        mk_lbl_sm(empty, hub_tr("点「打开网络」后复位灯具贴面板", "Tap Open net, then reset bulb near panel"),
                  p->t3);
        return;
    }

    size_t shown = 0;
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_dev_t *d = app_zigbee_gw_device_at(i);
        if (!d || d->short_addr == 0 || !d->online) {
            continue;
        }
        if (shown == 0) {
            mk_lbl_sm(body,
                      hub_tr("在线设备（点选后分配房间）", "Online devices (tap to assign room)"),
                      p->t3);
        }
        shown++;
        hub_wtype_t type = HUB_W_ONOFF;
        char cls_zh[16];
        char cls_en[16];
        app_zb_encode_t enc;
        app_zigbee_classify(d->profile_id ? d->profile_id : 0x0104,
                           d->device_id ? d->device_id : 0x0100, &type, &enc, cls_zh, sizeof(cls_zh),
                           cls_en, sizeof(cls_en));
        (void)enc;

        bool bound = app_zigbee_map_find_by_addr(d->short_addr, 0) != NULL;
        bool multi = (d->ep_count > 1);
        bool selected = (s_pick_addr == d->short_addr);
        zb_dev_ud_t *ud_all = ud_push(d->short_addr, 0);
        if (!ud_all) {
            break;
        }

        lv_obj_t *card = lv_obj_create(body);
        lv_obj_remove_style_all(card);
        style_card(card, selected);
        lv_obj_set_width(card, LV_PCT(100));
        lv_obj_set_height(card, LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_all(card, 10, 0);
        lv_obj_set_style_pad_row(card, 8, 0);
        if (selected) {
            lv_obj_set_style_border_side(card, LV_BORDER_SIDE_LEFT, 0);
            lv_obj_set_style_border_width(card, 3, 0);
            lv_obj_set_style_border_color(card, p->accent, 0);
        }

        /* Row: [ico+info] [全开] [全关] */
        lv_obj_t *row = lv_obj_create(card);
        lv_obj_remove_style_all(row);
        lv_obj_set_width(row, LV_PCT(100));
        lv_obj_set_height(row, 48);
        lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(row, 8, 0);

        lv_obj_t *info = lv_btn_create(row);
        lv_obj_remove_style_all(info);
        lv_obj_set_flex_grow(info, 1);
        lv_obj_set_height(info, LV_PCT(100));
        lv_obj_set_flex_flow(info, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(info, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_column(info, 8, 0);
        lv_obj_add_event_cb(info, pick_dev_cb, LV_EVENT_CLICKED, ud_all);

        hub_ico_t ico = HUB_ICO_BULB;
        if (type == HUB_W_PLUG) {
            ico = HUB_ICO_PLUG;
        } else if (type == HUB_W_CONTACT) {
            ico = HUB_ICO_LOCK;
        } else if (type == HUB_W_MOTION) {
            ico = HUB_ICO_SHIELD;
        } else if (type == HUB_W_ENV) {
            ico = HUB_ICO_GAUGE;
        } else if (type == HUB_W_RGB || type == HUB_W_DIMMER) {
            ico = HUB_ICO_BULB;
        }
        hub_ico_add(info, ico, selected ? p->accent : p->t2, 22);

        lv_obj_t *col = lv_obj_create(info);
        lv_obj_remove_style_all(col);
        lv_obj_set_flex_grow(col, 1);
        lv_obj_set_height(col, LV_PCT(100));
        lv_obj_set_flex_flow(col, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);
        lv_obj_clear_flag(col, LV_OBJ_FLAG_CLICKABLE);

        char left[48];
        if (multi) {
            snprintf(left, sizeof(left), "%s · 0x%04X ×%u", hub_tr(cls_zh, cls_en), d->short_addr,
                     (unsigned)d->ep_count);
        } else {
            snprintf(left, sizeof(left), "%s · 0x%04X", hub_tr(cls_zh, cls_en), d->short_addr);
        }
        mk_lbl(col, left, p->t1);

        char right[40];
        snprintf(right, sizeof(right), "%02X%02X%02X…  %s", d->mac[5], d->mac[6], d->mac[7],
                 bound ? hub_tr("已绑定", "bound") : hub_tr("未绑定", "free"));
        mk_lbl_sm(col, right, bound ? p->on : p->t3);

        /* Sensors are read-only — no all-on/off. */
        if (type != HUB_W_CONTACT && type != HUB_W_MOTION && type != HUB_W_ENV) {
            mk_chip(row, hub_tr("全开", "ALL"), true, ud_all, dev_on_cb);
            mk_chip(row, hub_tr("全关", "OFF"), false, ud_all, dev_off_cb);
        }

        if (multi) {
            lv_obj_t *gangs = lv_obj_create(card);
            lv_obj_remove_style_all(gangs);
            lv_obj_set_width(gangs, LV_PCT(100));
            lv_obj_set_height(gangs, 36);
            lv_obj_set_flex_flow(gangs, LV_FLEX_FLOW_ROW);
            lv_obj_set_flex_align(gangs, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER,
                                  LV_FLEX_ALIGN_CENTER);
            lv_obj_set_style_pad_column(gangs, 6, 0);

            mk_lbl_sm(gangs, hub_tr("分路", "Gangs"), p->t3);
            for (uint8_t gi = 0; gi < d->ep_count && gi < APP_ZB_EP_MAX; gi++) {
                uint8_t ep = d->eps[gi] ? d->eps[gi] : (uint8_t)(gi + 1);
                zb_dev_ud_t *ud_ep = ud_push(d->short_addr, ep);
                if (!ud_ep) {
                    break;
                }
                char lab[8];
                snprintf(lab, sizeof(lab), "L%u", (unsigned)(gi + 1));
                lv_obj_t *chip = mk_chip(gangs, lab, false, ud_ep, dev_toggle_cb);
                lv_obj_set_width(chip, 48);
            }
        }
    }
    if (shown == 0) {
        lv_obj_t *empty = lv_obj_create(body);
        lv_obj_remove_style_all(empty);
        style_card(empty, false);
        lv_obj_set_width(empty, LV_PCT(100));
        lv_obj_set_height(empty, 72);
        lv_obj_set_flex_flow(empty, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_flex_align(empty, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER,
                              LV_FLEX_ALIGN_CENTER);
        lv_obj_set_style_pad_all(empty, 12, 0);
        mk_lbl(empty, hub_tr("暂无在线设备", "No online devices"), p->t2);
        mk_lbl_sm(empty,
                  hub_tr("点「刷新列表」清除离线 · 或「打开网络」入网",
                         "Refresh to drop offline · or Open net to join"),
                  p->t3);
    }
}

static void poll_timer_cb(lv_timer_t *t)
{
    (void)t;
    if (hub_ui_route() != HUB_ROUTE_GATEWAY) {
        return;
    }
    const hub_palette_t *p = hub_palette();
    uint16_t left = app_zigbee_gw_join_remaining_s();

    if (s_win_lbl != NULL && lv_obj_is_valid(s_win_lbl)) {
        if (left > 0) {
            char msg[72];
            snprintf(msg, sizeof(msg),
                     hub_tr("入网中 · 剩余 %us — 复位灯具贴面板",
                            "Joining · %us left — reset bulb near panel"),
                     left);
            lv_label_set_text(s_win_lbl, msg);
            lv_obj_set_style_text_color(s_win_lbl, p->ink_on, 0);
            lv_obj_add_flag(s_win_lbl, LV_OBJ_FLAG_USER_1);
            if (s_win_bar && lv_obj_is_valid(s_win_bar)) {
                lv_obj_clear_flag(s_win_bar, LV_OBJ_FLAG_HIDDEN);
                lv_obj_set_style_bg_color(s_win_bar, p->on, 0);
            }
        } else if (lv_obj_has_flag(s_win_lbl, LV_OBJ_FLAG_USER_1)) {
            lv_obj_clear_flag(s_win_lbl, LV_OBJ_FLAG_USER_1);
            lv_label_set_text(s_win_lbl,
                              hub_tr("窗口已关 — 无设备则关知易棒后重试",
                                     "Window closed — retry after powering off Zhiyi stick"));
            lv_obj_set_style_text_color(s_win_lbl, p->t2, 0);
            if (s_win_bar && lv_obj_is_valid(s_win_bar)) {
                lv_obj_set_style_bg_color(s_win_bar, p->bg_elev, 0);
            }
        }
    }
    size_t n = app_zigbee_gw_device_count();
    if (n != s_last_count) {
        s_last_count = n;
        hub_ui_refresh();
    }
}

void hub_build_zigbee(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    hub_model_t *m = hub_model();
    lv_obj_t *shell = hub_shell_create(parent, hub_tr("Zigbee 组网", "Zigbee join"), true);
    lv_obj_t *body = hub_shell_body(shell);
    lv_obj_set_style_pad_row(body, 10, 0);

    bool ok = false;
    int health = 0;
    for (int i = 0; i < HUB_PROTO_COUNT; i++) {
        if (m->protos[i].id && strcmp(m->protos[i].id, "zigbee") == 0) {
            ok = m->protos[i].ok;
            health = m->protos[i].health;
            break;
        }
    }
    const bool link = app_zigbee_gw_link_ok();
    size_t joined = app_zigbee_gw_device_count();

    /* —— Status card —— */
    lv_obj_t *status = lv_obj_create(body);
    lv_obj_remove_style_all(status);
    style_card(status, link);
    lv_obj_set_width(status, LV_PCT(100));
    lv_obj_set_height(status, 56);
    lv_obj_set_flex_flow(status, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(status, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(status, 10, 0);
    lv_obj_set_style_pad_column(status, 10, 0);
    hub_ico_add(status, HUB_ICO_BUS, link ? p->on : p->alert, 24);

    lv_obj_t *st_col = lv_obj_create(status);
    lv_obj_remove_style_all(st_col);
    lv_obj_set_flex_grow(st_col, 1);
    lv_obj_set_height(st_col, LV_PCT(100));
    lv_obj_set_flex_flow(st_col, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(st_col, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER);

    char st[72];
    snprintf(st, sizeof(st),
             hub_tr("协调器 %s · 健康 %d", "Coord %s · health %d"),
             link ? "OK" : hub_tr("无应答", "no reply"), health);
    mk_lbl(st_col, st, (ok || link) ? p->t1 : p->alert);

    char st2[40];
    snprintf(st2, sizeof(st2), hub_tr("已入网 %u 台", "%u joined"), (unsigned)joined);
    mk_lbl_sm(st_col, st2, p->t3);
    (void)ok;

    /* —— Actions —— */
    lv_obj_t *row1 = lv_obj_create(body);
    lv_obj_remove_style_all(row1);
    lv_obj_set_width(row1, LV_PCT(100));
    lv_obj_set_height(row1, 48);
    lv_obj_set_flex_flow(row1, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_column(row1, 8, 0);
    mk_tool_btn(row1, hub_tr("打开网络", "Open net"), true, permit_cb);
    mk_tool_btn(row1, hub_tr("刷新列表", "Refresh"), false, refresh_cb);

    /* —— Join banner —— */
    s_win_bar = lv_obj_create(body);
    lv_obj_remove_style_all(s_win_bar);
    style_card(s_win_bar, false);
    lv_obj_set_width(s_win_bar, LV_PCT(100));
    lv_obj_set_height(s_win_bar, 40);
    lv_obj_set_flex_flow(s_win_bar, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(s_win_bar, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(s_win_bar, 12, 0);
    s_win_lbl = mk_lbl_sm(s_win_bar,
                          hub_tr("准备就绪 — 点「打开网络」开始入网",
                                 "Ready — tap Open net to start joining"),
                          p->t2);
    lv_obj_add_flag(s_win_lbl, LV_OBJ_FLAG_USER_1);
    if (app_zigbee_gw_join_remaining_s() == 0) {
        /* Keep banner visible as idle hint */
    }

    fill_device_list(body);

    if (s_pick_addr != 0) {
        show_assign_panel(body);
    }

    s_last_count = joined;
    if (s_poll == NULL) {
        s_poll = lv_timer_create(poll_timer_cb, 1000, NULL);
    }
}

#else /* !ZIGBEE_GW */

void hub_build_zigbee(lv_obj_t *parent)
{
    const hub_palette_t *p = hub_palette();
    lv_obj_t *shell = hub_shell_create(parent, hub_tr("总线", "Gateway"), true);
    lv_obj_t *body = hub_shell_body(shell);
    mk_lbl(body, hub_tr("Zigbee 网关未启用", "Zigbee GW disabled"), p->t3);
}

#endif
