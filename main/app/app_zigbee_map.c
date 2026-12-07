#include "app_zigbee_map.h"
#include "app_zigbee_map_config.h"
#include "app_zigbee_gw.h"
#include "app_zigbee_scene.h"

#include "sdkconfig.h"
#include "esp_log.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl_rt_tuning.h"

#include <stdio.h>
#include <string.h>

static const char *TAG = "zb_map";

#define ZB_NVS_NS "app_zbmap"
#define ZB_NVS_KEY "tbl"
#define ZB_SLOT_MAX (HUB_ROOM_COUNT * HUB_WIDGET_MAX)
#define ZB_MAP_PERSIST_STACK 3072

#ifndef CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS
#define CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS 0
#endif

static app_zigbee_binding_t s_rt[HUB_ROOM_COUNT][HUB_WIDGET_MAX];
static app_zigbee_binding_t s_flat[ZB_SLOT_MAX];
static size_t s_flat_n;
static bool s_inited;
#if CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS
static volatile bool s_nvs_dirty;
static TaskHandle_t s_persist_task;
#endif

app_zb_encode_t app_zigbee_map_encode_for_type(hub_wtype_t type)
{
    switch (type) {
    case HUB_W_ONOFF:
    case HUB_W_FAN:
    case HUB_W_PLUG:
        return APP_ZB_ENC_ONOFF;
    case HUB_W_CONTACT:
    case HUB_W_MOTION:
    case HUB_W_ENV:
        return APP_ZB_ENC_SENSOR;
    case HUB_W_DIMMER:
    case HUB_W_RGB:
    default:
        return APP_ZB_ENC_LEVEL;
    }
}

void app_zigbee_classify_ex(uint16_t profile_id, uint16_t device_id, uint16_t in_cl_mask,
                            hub_wtype_t *type, app_zb_encode_t *enc, char *label_zh, size_t zh_sz,
                            char *label_en, size_t en_sz)
{
    (void)profile_id;
    hub_wtype_t t = HUB_W_ONOFF;
    const char *zh = "设备";
    const char *en = "Device";

    /* Cluster-first: OEM sensors often advertise a wrong device_id.
     * Dual-tech (PIR + 24GHz): Occupancy 0x0406 + IAS 0x0500 → presence. */
    if (in_cl_mask & (APP_ZB_CL_TEMP | APP_ZB_CL_HUM)) {
        t = HUB_W_ENV;
        zh = "温湿度";
        en = "Climate";
    } else if ((in_cl_mask & APP_ZB_CL_OCC) && (in_cl_mask & APP_ZB_CL_IAS)) {
        t = HUB_W_MOTION;
        zh = "双鉴存在";
        en = "Presence";
    } else if (in_cl_mask & APP_ZB_CL_OCC) {
        t = HUB_W_MOTION;
        zh = "人体存在";
        en = "Presence";
    } else if (in_cl_mask & APP_ZB_CL_IAS) {
        t = HUB_W_CONTACT;
        zh = "门窗";
        en = "Contact";
    } else {
        switch (device_id) {
        case 0x0102: /* color dimmable light */
        case 0x010D: /* extended color light */
            t = HUB_W_RGB;
            zh = "彩灯";
            en = "RGB";
            break;
        case 0x0101: /* dimmable light */
        case 0x010C: /* white tunable */
            t = HUB_W_DIMMER;
            zh = "调光灯";
            en = "Dimmer";
            break;
        case 0x0100: /* on/off light */
            t = HUB_W_ONOFF;
            zh = "灯";
            en = "Light";
            break;
        case 0x0009: /* mains outlet */
        case 0x000A:
        case 0x010A:
        case 0x0051: /* on/off plug-in unit (HA) */
            t = HUB_W_PLUG;
            zh = "插座";
            en = "Plug";
            break;
        case 0x0000: /* on/off switch */
        case 0x0103: /* on/off light switch */
        case 0x0003:
            t = HUB_W_ONOFF;
            zh = "开关";
            en = "Switch";
            break;
        case 0x0400: /* IAS Zone — door/window contact by default */
        case 0x000D: /* simple sensor */
            t = HUB_W_CONTACT;
            zh = "门窗";
            en = "Contact";
            break;
        case 0x0107: /* occupancy / presence sensor (incl. mmWave) */
            t = HUB_W_MOTION;
            zh = "人体存在";
            en = "Presence";
            break;
        case 0x0302: /* temperature sensor */
        case 0x0402:
        case 0x0303: /* humidity */
            t = HUB_W_ENV;
            zh = "温湿度";
            en = "Climate";
            break;
        default:
            t = HUB_W_ONOFF;
            zh = "开关灯";
            en = "Light";
            break;
        }
    }

    if (type) {
        *type = t;
    }
    if (enc) {
        *enc = app_zigbee_map_encode_for_type(t);
    }
    if (label_zh && zh_sz) {
        strncpy(label_zh, zh, zh_sz - 1);
        label_zh[zh_sz - 1] = '\0';
    }
    if (label_en && en_sz) {
        strncpy(label_en, en, en_sz - 1);
        label_en[en_sz - 1] = '\0';
    }
}

void app_zigbee_classify(uint16_t profile_id, uint16_t device_id, hub_wtype_t *type,
                        app_zb_encode_t *enc, char *label_zh, size_t zh_sz, char *label_en,
                        size_t en_sz)
{
    app_zigbee_classify_ex(profile_id, device_id, 0, type, enc, label_zh, zh_sz, label_en, en_sz);
}

void app_zigbee_map_suggest(int room, int slot, hub_wtype_t type, app_zigbee_binding_t *out)
{
    if (!out) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return;
    }
    out->enabled = true;
    out->room = (int8_t)room;
    out->slot = (int8_t)slot;
    out->type = type;
    out->short_addr = 0; /* unbound until real bind */
    out->endpoint = 1;
    out->profile = 0;
    /* Sensors are report-driven; polling OnOff/Level would fail / waste airtime. */
    out->poll = (type != HUB_W_CONTACT && type != HUB_W_MOTION && type != HUB_W_ENV);
    out->encode = app_zigbee_map_encode_for_type(type);
}

static void rebuild_flat(void)
{
    s_flat_n = 0;
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (!s_rt[r][s].enabled || s_rt[r][s].short_addr == 0) {
                continue;
            }
            s_flat[s_flat_n++] = s_rt[r][s];
        }
    }
}

static void clear_rt(void)
{
    memset(s_rt, 0, sizeof(s_rt));
}

static void apply_seed(void)
{
    size_t n = sizeof(s_app_zigbee_map_seed) / sizeof(s_app_zigbee_map_seed[0]);
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_binding_t *b = &s_app_zigbee_map_seed[i];
        if (b->short_addr == 0 || !b->enabled) {
            continue;
        }
        if (b->room < 0 || b->room >= HUB_ROOM_COUNT || b->slot < 0 || b->slot >= HUB_WIDGET_MAX) {
            continue;
        }
        s_rt[b->room][b->slot] = *b;
    }
}

static bool load_nvs(void)
{
#if !CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS
    return false;
#else
    nvs_handle_t h;
    if (nvs_open(ZB_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    size_t need = sizeof(s_rt);
    esp_err_t err = nvs_get_blob(h, ZB_NVS_KEY, s_rt, &need);
    nvs_close(h);
    if (err != ESP_OK || need != sizeof(s_rt)) {
        return false;
    }
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].short_addr != 0) {
                s_rt[r][s].enabled = true;
                s_rt[r][s].room = (int8_t)r;
                s_rt[r][s].slot = (int8_t)s;
            }
        }
    }
    return true;
#endif
}

#if CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS
static esp_err_t map_save_now(void)
{
    nvs_handle_t h;
    if (nvs_open(ZB_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return ESP_FAIL;
    }
    esp_err_t err = nvs_set_blob(h, ZB_NVS_KEY, s_rt, sizeof(s_rt));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

static void map_persist_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Settle UI navigation/rebuild before Flash — avoids bind→room tear. */
        vTaskDelay(pdMS_TO_TICKS(320));
        while (s_nvs_dirty) {
            s_nvs_dirty = false;
            vTaskDelay(pdMS_TO_TICKS(80));
            if (s_nvs_dirty) {
                continue;
            }
            esp_err_t err = map_save_now();
            if (err != ESP_OK) {
                ESP_LOGW(TAG, "bg NVS save failed: %s", esp_err_to_name(err));
                vTaskDelay(pdMS_TO_TICKS(400));
                if (s_nvs_dirty) {
                    (void)map_save_now();
                }
            }
        }
    }
}

static void map_persist_ensure_task(void)
{
    if (s_persist_task) {
        return;
    }
    int prio = lvgl_rt_ui_bg_task_priority();
    if (prio < 1) {
        prio = 1;
    }
    BaseType_t ok = xTaskCreate(map_persist_task, "zb_map_nv", ZB_MAP_PERSIST_STACK, NULL, prio,
                                &s_persist_task);
    if (ok != pdPASS) {
        s_persist_task = NULL;
        ESP_LOGW(TAG, "persist task create failed — sync fallback");
    }
}
#endif

esp_err_t app_zigbee_map_save(void)
{
    rebuild_flat();
#if !CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS
    return ESP_OK;
#else
    /* Prefer deferred commit — never block LVGL on Flash during bind/refresh. */
    s_nvs_dirty = true;
    map_persist_ensure_task();
    if (s_persist_task) {
        (void)xTaskNotifyGive(s_persist_task);
        return ESP_OK;
    }
    return map_save_now();
#endif
}

void app_zigbee_map_rebuild_model(void)
{
    hub_model_clear_all_widgets();
    /* Compact per-room: walk slots in order (static — avoid stack pressure on app_main). */
    static app_zigbee_binding_t s_compacted[HUB_WIDGET_MAX];
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        int n = 0;
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].enabled && s_rt[r][s].short_addr != 0) {
                s_compacted[n++] = s_rt[r][s];
            }
        }
        memset(s_rt[r], 0, sizeof(s_rt[r]));
        for (int s = 0; s < n; s++) {
            app_zigbee_binding_t *b = &s_compacted[s];
            char zh[HUB_WIDGET_NAME_MAX];
            char en[HUB_WIDGET_NAME_MAX];
            snprintf(zh, sizeof(zh), "%s-%04X", hub_model_wtype_label(b->type), b->short_addr);
            /* English: short type tag */
            const char *en_base = "Dev";
            switch (b->type) {
            case HUB_W_DIMMER:
                en_base = "Dim";
                break;
            case HUB_W_RGB:
                en_base = "RGB";
                break;
            case HUB_W_PLUG:
                en_base = "Plug";
                break;
            case HUB_W_CONTACT:
                en_base = "Door";
                break;
            case HUB_W_MOTION:
                en_base = "Pres";
                break;
            case HUB_W_ENV:
                en_base = "TH";
                break;
            case HUB_W_ONOFF:
                en_base = "Sw";
                break;
            default:
                break;
            }
            snprintf(en, sizeof(en), "%s-%04X", en_base, b->short_addr);
            int slot = hub_model_add_widget_named(r, b->type, zh, en);
            if (slot < 0) {
                break;
            }
            s_rt[r][slot] = *b;
            s_rt[r][slot].room = (int8_t)r;
            s_rt[r][slot].slot = (int8_t)slot;
            s_rt[r][slot].enabled = true;
            s_rt[r][slot].encode = app_zigbee_map_encode_for_type(b->type);
        }
    }
    rebuild_flat();
    hub_model_sync_legacy();
    int first = hub_model_first_room_with_devices();
    if (first >= 0) {
        hub_model_set_room(first);
    }
    ESP_LOGI(TAG, "rebuild_model: %u bound rows", (unsigned)s_flat_n);
    /* Scene packs key by NWK — refresh room/slot after compact. */
    app_zigbee_scene_sync_map();
}

void app_zigbee_map_ensure(int room, int slot, hub_wtype_t type)
{
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return;
    }
    app_zigbee_binding_t *b = &s_rt[room][slot];
    if (b->short_addr == 0) {
        /* Do not invent fake NWK addresses */
        b->room = (int8_t)room;
        b->slot = (int8_t)slot;
        b->type = type;
        b->encode = app_zigbee_map_encode_for_type(type);
        b->endpoint = b->endpoint ? b->endpoint : 1;
        b->poll = true;
        return;
    }
    b->room = (int8_t)room;
    b->slot = (int8_t)slot;
    if (b->type != type) {
        b->type = type;
        b->encode = app_zigbee_map_encode_for_type(type);
    }
}

void app_zigbee_map_sync_model(void)
{
    /* Product path: model is driven by map, not the reverse. */
    app_zigbee_map_rebuild_model();
}

void app_zigbee_map_on_widget_added(int room, int slot, hub_wtype_t type)
{
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return;
    }
    app_zigbee_map_suggest(room, slot, type, &s_rt[room][slot]);
    rebuild_flat();
}

void app_zigbee_map_on_widget_removed(int room, int slot)
{
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return;
    }
    for (int s = slot; s < HUB_WIDGET_MAX - 1; s++) {
        s_rt[room][s] = s_rt[room][s + 1];
        s_rt[room][s].slot = (int8_t)s;
        s_rt[room][s].room = (int8_t)room;
    }
    memset(&s_rt[room][HUB_WIDGET_MAX - 1], 0, sizeof(s_rt[0][0]));
    rebuild_flat();
}

void app_zigbee_map_remap_addr(uint16_t old_addr, uint16_t new_addr)
{
    if (!s_inited || old_addr == 0 || new_addr == 0 || old_addr == new_addr) {
        return;
    }
    bool changed = false;
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].enabled && s_rt[r][s].short_addr == old_addr) {
                s_rt[r][s].short_addr = new_addr;
                changed = true;
            }
        }
    }
    if (changed) {
        rebuild_flat();
        (void)app_zigbee_map_save();
        ESP_LOGI(TAG, "remap bindings 0x%04X → 0x%04X", old_addr, new_addr);
    }
}

bool app_zigbee_map_has_addr(uint16_t short_addr)
{
    if (!s_inited || short_addr == 0) {
        return false;
    }
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].enabled && s_rt[r][s].short_addr == short_addr) {
                return true;
            }
        }
    }
    return false;
}

void app_zigbee_map_clear_addr(uint16_t short_addr)
{
    if (!s_inited || short_addr == 0) {
        return;
    }
    bool any = false;
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        bool room_hit = false;
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].enabled && s_rt[r][s].short_addr == short_addr) {
                memset(&s_rt[r][s], 0, sizeof(s_rt[r][s]));
                room_hit = true;
            }
        }
        if (!room_hit) {
            continue;
        }
        any = true;
        app_zigbee_binding_t compacted[HUB_WIDGET_MAX];
        int n = 0;
        memset(compacted, 0, sizeof(compacted));
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].enabled && s_rt[r][s].short_addr != 0) {
                compacted[n] = s_rt[r][s];
                compacted[n].room = (int8_t)r;
                compacted[n].slot = (int8_t)n;
                n++;
            }
        }
        memcpy(s_rt[r], compacted, sizeof(compacted));
    }
    if (any) {
        rebuild_flat();
        app_zigbee_map_rebuild_model();
        (void)app_zigbee_map_save();
        ESP_LOGI(TAG, "cleared map bindings for NWK=0x%04X", short_addr);
    }
}

esp_err_t app_zigbee_map_bind(int room, int slot, uint16_t short_addr, uint8_t ep)
{
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return ESP_ERR_INVALID_ARG;
    }
    if (short_addr == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    hub_model_t *m = hub_model();
    hub_wtype_t type = HUB_W_ONOFF;
    if (m && slot < m->widget_count[room]) {
        type = m->widgets[room][slot].type;
    }
    app_zigbee_binding_t *b = &s_rt[room][slot];
    b->enabled = true;
    b->room = (int8_t)room;
    b->slot = (int8_t)slot;
    b->type = type;
    b->short_addr = short_addr;
    b->endpoint = ep;
    b->poll = true;
    b->encode = app_zigbee_map_encode_for_type(type);
    rebuild_flat();
    ESP_LOGI(TAG, "bind room=%d slot=%d → 0x%04X ep=%u", room, slot, short_addr, ep);
    return ESP_OK;
}

esp_err_t app_zigbee_map_bind_device(int room, uint16_t short_addr, uint8_t ep, hub_wtype_t type,
                                     const char *name_zh, const char *name_en)
{
    if (room < 0 || room >= HUB_ROOM_COUNT || short_addr == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (type >= HUB_W_TYPE_COUNT) {
        type = HUB_W_ONOFF;
    }
    /* Replace existing bind for same device (any EP / device-level) */
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            if (s_rt[r][s].short_addr == short_addr) {
                memset(&s_rt[r][s], 0, sizeof(s_rt[r][s]));
            }
        }
    }
    /* Find free slot in target room */
    int slot = -1;
    for (int s = 0; s < HUB_WIDGET_MAX; s++) {
        if (s_rt[room][s].short_addr == 0) {
            slot = s;
            break;
        }
    }
    if (slot < 0) {
        return ESP_ERR_NO_MEM;
    }

    char zh[HUB_WIDGET_NAME_MAX];
    char en[HUB_WIDGET_NAME_MAX];
    if (name_zh && name_zh[0]) {
        strncpy(zh, name_zh, sizeof(zh) - 1);
        zh[sizeof(zh) - 1] = '\0';
    } else {
        snprintf(zh, sizeof(zh), "%s-%04X", hub_model_wtype_label(type), short_addr);
    }
    if (name_en && name_en[0]) {
        strncpy(en, name_en, sizeof(en) - 1);
        en[sizeof(en) - 1] = '\0';
    } else {
        snprintf(en, sizeof(en), "Dev-%04X", short_addr);
    }

    s_rt[room][slot].enabled = true;
    s_rt[room][slot].room = (int8_t)room;
    s_rt[room][slot].slot = (int8_t)slot;
    s_rt[room][slot].type = type;
    s_rt[room][slot].short_addr = short_addr;
    s_rt[room][slot].endpoint = ep;
    s_rt[room][slot].poll = true;
    s_rt[room][slot].encode = app_zigbee_map_encode_for_type(type);

    app_zigbee_map_rebuild_model();
    /* After rebuild, names are regenerated; re-apply custom names if provided */
    if (name_zh || name_en) {
        hub_widget_t *w = hub_model_widget_by_slot(room, slot);
        /* slot may have shifted after compact — find by addr */
        const app_zigbee_binding_t *b = app_zigbee_map_find_by_addr(short_addr, ep);
        if (b) {
            w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
            if (w) {
                if (name_zh && name_zh[0]) {
                    strncpy(w->name, name_zh, HUB_WIDGET_NAME_MAX - 1);
                }
                if (name_en && name_en[0]) {
                    strncpy(w->name_en, name_en, HUB_WIDGET_NAME_MAX - 1);
                }
            }
        }
    }
    (void)app_zigbee_map_save();
    ESP_LOGI(TAG, "bind_device 0x%04X/%u → room=%d", short_addr, ep, room);
    return ESP_OK;
}

esp_err_t app_zigbee_map_init(void)
{
    if (s_inited) {
        return ESP_OK;
    }
    clear_rt();
    if (!load_nvs()) {
        apply_seed();
        ESP_LOGI(TAG, "seed applied (bound-only)");
    } else {
        ESP_LOGI(TAG, "loaded NVS Zigbee map");
    }
    app_zigbee_map_rebuild_model();
    s_inited = true;
    return ESP_OK;
}

const app_zigbee_binding_t *app_zigbee_map_table(size_t *out_count)
{
    if (!s_inited) {
        (void)app_zigbee_map_init();
    }
    if (out_count) {
        *out_count = s_flat_n;
    }
    return s_flat;
}

const app_zigbee_binding_t *app_zigbee_map_find(int room, int slot)
{
    if (!s_inited) {
        (void)app_zigbee_map_init();
    }
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return NULL;
    }
    const app_zigbee_binding_t *b = &s_rt[room][slot];
    if (!b->enabled || b->short_addr == 0) {
        return NULL;
    }
    return b;
}

app_zigbee_binding_t *app_zigbee_map_get(int room, int slot)
{
    if (!s_inited) {
        (void)app_zigbee_map_init();
    }
    if (room < 0 || room >= HUB_ROOM_COUNT || slot < 0 || slot >= HUB_WIDGET_MAX) {
        return NULL;
    }
    return &s_rt[room][slot];
}

const app_zigbee_binding_t *app_zigbee_map_find_by_addr(uint16_t short_addr, uint8_t ep)
{
    if (!s_inited || short_addr == 0) {
        return NULL;
    }
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
            const app_zigbee_binding_t *b = &s_rt[r][s];
            if (b->enabled && b->short_addr == short_addr &&
                (ep == 0 || b->endpoint == 0 || b->endpoint == ep)) {
                return b;
            }
        }
    }
    return NULL;
}

bool app_zigbee_map_encode(const app_zigbee_binding_t *b, const hub_widget_t *w, uint16_t *out_val)
{
    if (!b || !w || !out_val || !b->enabled || b->short_addr == 0) {
        return false;
    }
    switch (b->encode) {
    case APP_ZB_ENC_ONOFF:
        *out_val = w->on ? 1u : 0u;
        return true;
    case APP_ZB_ENC_LEVEL: {
        int level = w->level;
        if (level < 0) {
            level = 0;
        }
        if (level > 100) {
            level = 100;
        }
        if (!w->on && (w->type == HUB_W_DIMMER || w->type == HUB_W_RGB || w->type == HUB_W_FAN)) {
            level = 0;
        }
        *out_val = (uint16_t)level;
        return true;
    }
    case APP_ZB_ENC_SENSOR:
    default:
        return false; /* read-only */
    }
}

bool app_zigbee_map_apply_val(const app_zigbee_binding_t *b, uint16_t val)
{
    if (!b || !b->enabled) {
        return false;
    }
    hub_widget_t *w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
    if (!w || !w->enabled) {
        return false;
    }

    bool changed = false;
    switch (b->encode) {
    case APP_ZB_ENC_ONOFF:
    case APP_ZB_ENC_SENSOR: {
        if (w->type == HUB_W_ENV) {
            /* Legacy path: treat as temp °C when encode-only apply is used. */
            int t = (int)val;
            if (t < -40) {
                t = -40;
            }
            if (t > 80) {
                t = 80;
            }
            if (w->level != t) {
                hub_model_set_widget_level((int)b->room, (int)b->slot, t);
                changed = true;
            }
            break;
        }
        bool want = (val != 0);
        if (w->on != want) {
            hub_model_toggle_widget((int)b->room, (int)b->slot);
            changed = true;
        }
        break;
    }
    case APP_ZB_ENC_LEVEL: {
        int level = (int)val;
        if (level < 0) {
            level = 0;
        }
        if (level > 100) {
            level = 100;
        }
        if (w->level != level) {
            hub_model_set_widget_level((int)b->room, (int)b->slot, level);
            changed = true;
            w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
            if (!w) {
                break;
            }
        }
        if (w->type == HUB_W_DIMMER || w->type == HUB_W_RGB || w->type == HUB_W_FAN ||
            w->type == HUB_W_PLUG || w->type == HUB_W_ONOFF) {
            bool want_on = (level > 0);
            if (w->on != want_on) {
                hub_model_toggle_widget((int)b->room, (int)b->slot);
                changed = true;
            }
        }
        break;
    }
    default:
        break;
    }

    if (changed) {
        hub_model_sync_legacy();
    }
    return changed;
}
