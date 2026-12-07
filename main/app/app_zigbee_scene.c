#include "app_zigbee_scene.h"

#include "app_bus_bridge.h"
#include "app_zigbee_map.h"
#include "gui_task.h"
#include "hub_model.h"
#include "hub_ui.h"
#include "sdkconfig.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lvgl_rt_tuning.h"
#include "nvs.h"

#include <limits.h>
#include <string.h>

#if defined(CONFIG_APP_ENABLE_ZIGBEE_GW) && CONFIG_APP_ENABLE_ZIGBEE_GW

static const char *TAG = "zb_scene";

#define SCENE_NVS_NS "zb_scene"
#define SCENE_NVS_KEY "packs"
#define SCENE_NVS_VER 3 /* v3: short_addr primary key on each scene_dev */
#define SCENE_DEBOUNCE_MS 2000 /* per-pack only — never block a different scene (home↔away) */
/** Let LVGL finish a frame before Flash erase/write stalls the bus. */
#define SCENE_PERSIST_SETTLE_MS 280
#define SCENE_PERSIST_STACK 3072

typedef struct __attribute__((packed)) {
    uint8_t ver;
    uint8_t count;
    uint8_t reserved[2];
    app_zb_scene_pack_t packs[APP_ZB_SCENE_COUNT];
} scene_nvs_blob_t;

static const char *const k_ids[APP_ZB_SCENE_COUNT] = {
    "home", "away", "movie", "sleep", "guest", "eco",
};

static app_zb_scene_pack_t s_packs[APP_ZB_SCENE_COUNT];
static scene_nvs_blob_t s_nvs_blob; /* never put ~1.2KB blob on task stacks */
static bool s_inited;
static bool s_init_busy; /* block find→init recursion during load_nvs */
static char s_edit_id[APP_ZB_SCENE_ID_MAX];
static TickType_t s_last_fire[APP_ZB_SCENE_COUNT];
static int16_t s_last_temp = INT16_MIN;
static int16_t s_last_rh = -1;
static uint8_t s_env_side[APP_ZB_SCENE_COUNT]; /* 0 unknown, 1 below/outside, 2 armed side */
static bool s_nvs_dirty;
static TaskHandle_t s_persist_task;
static portMUX_TYPE s_packs_mux = portMUX_INITIALIZER_UNLOCKED;

static void ui_refresh_cb(void *arg)
{
    (void)arg;
    /* Avoid full tear while editing scene detail. */
    if (hub_ui_route_is_editing()) {
        hub_ui_notify_soft();
    } else {
        hub_ui_refresh();
    }
}

static esp_err_t scene_save_now(void)
{
    /* Snapshot under lock so LVGL can keep mutating RAM packs. */
    scene_nvs_blob_t *blob = &s_nvs_blob;
    portENTER_CRITICAL(&s_packs_mux);
    memset(blob, 0, sizeof(*blob));
    blob->ver = SCENE_NVS_VER;
    blob->count = APP_ZB_SCENE_COUNT;
    memcpy(blob->packs, s_packs, sizeof(s_packs));
    portEXIT_CRITICAL(&s_packs_mux);

    nvs_handle_t h;
    if (nvs_open(SCENE_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return ESP_FAIL;
    }
    esp_err_t err = nvs_set_blob(h, SCENE_NVS_KEY, blob, sizeof(*blob));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    if (err == ESP_OK) {
        s_nvs_dirty = false;
    }
    return err;
}

static void scene_persist_task(void *arg)
{
    (void)arg;
    for (;;) {
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Coalesce rapid kicks; never run Flash beside an in-flight LVGL rebuild. */
        vTaskDelay(pdMS_TO_TICKS(SCENE_PERSIST_SETTLE_MS));
        while (ulTaskNotifyTake(pdTRUE, 0) > 0) {
            vTaskDelay(pdMS_TO_TICKS(80));
        }
        /* Never time out into a mid-edit Flash write — that tears the LCD. */
        if (hub_ui_route_is_editing()) {
            continue; /* stay dirty; leave-path flush() will notify again */
        }
        if (!s_nvs_dirty) {
            continue;
        }
        esp_err_t err = scene_save_now();
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "bg NVS save failed: %s", esp_err_to_name(err));
            vTaskDelay(pdMS_TO_TICKS(500));
            if (s_nvs_dirty && !hub_ui_route_is_editing()) {
                (void)scene_save_now();
            }
        }
    }
}

static void scene_persist_ensure_task(void)
{
    if (s_persist_task) {
        return;
    }
    int prio = lvgl_rt_ui_bg_task_priority();
    if (prio < 1) {
        prio = 1;
    }
    BaseType_t ok = xTaskCreate(scene_persist_task, "zb_sc_nv", SCENE_PERSIST_STACK, NULL, prio,
                                &s_persist_task);
    if (ok != pdPASS) {
        s_persist_task = NULL;
        ESP_LOGW(TAG, "persist task create failed — sync fallback");
    }
}

/** Mark dirty + kick low-prio worker. Never blocks LVGL on Flash. */
static void scene_save_schedule(void)
{
    s_nvs_dirty = true;
    /* Edit page: RAM only — do not wake worker (avoids any Flash until leave). */
    if (hub_ui_route_is_editing()) {
        return;
    }
    scene_persist_ensure_task();
    if (s_persist_task) {
        (void)xTaskNotifyGive(s_persist_task);
        return;
    }
    (void)scene_save_now();
}

static bool is_actuator(hub_wtype_t t)
{
    return t == HUB_W_ONOFF || t == HUB_W_DIMMER || t == HUB_W_RGB || t == HUB_W_PLUG ||
           t == HUB_W_FAN;
}

static bool is_sensor(hub_wtype_t t)
{
    return t == HUB_W_CONTACT || t == HUB_W_MOTION || t == HUB_W_ENV;
}

static int find_dev_by_addr(app_zb_scene_pack_t *p, uint16_t short_addr)
{
    if (!p || short_addr == 0) {
        return -1;
    }
    for (uint8_t i = 0; i < p->ndev && i < APP_ZB_SCENE_DEVS; i++) {
        if (p->devs[i].short_addr == short_addr) {
            return (int)i;
        }
    }
    return -1;
}

static int find_dev(app_zb_scene_pack_t *p, int room, int slot)
{
    if (!p) {
        return -1;
    }
    const app_zigbee_binding_t *b = app_zigbee_map_find(room, slot);
    if (b && b->short_addr != 0) {
        int by_addr = find_dev_by_addr(p, b->short_addr);
        if (by_addr >= 0) {
            return by_addr;
        }
    }
    for (uint8_t i = 0; i < p->ndev && i < APP_ZB_SCENE_DEVS; i++) {
        if (p->devs[i].room == (uint8_t)room && p->devs[i].slot == (uint8_t)slot) {
            return (int)i;
        }
    }
    return -1;
}

static uint16_t map_addr_at(int room, int slot)
{
    const app_zigbee_binding_t *b = app_zigbee_map_find(room, slot);
    return (b && b->enabled) ? b->short_addr : 0;
}

static void seed_one(app_zb_scene_pack_t *p, const char *id)
{
    memset(p, 0, sizeof(*p));
    strncpy(p->id, id, sizeof(p->id) - 1);
    p->trig_room = -1;
    p->thr = 28;
    p->trig = (uint8_t)APP_ZB_SCENE_TRIG_NONE;
    p->auto_en = 0;

    /* Seed linked actuators from current map with scene-ish defaults. */
    size_t n = 0;
    const app_zigbee_binding_t *t = app_zigbee_map_table(&n);
    for (size_t i = 0; i < n && p->ndev < APP_ZB_SCENE_DEVS; i++) {
        if (!t[i].enabled || t[i].short_addr == 0) {
            continue;
        }
        if (!is_actuator(t[i].type) && !is_sensor(t[i].type)) {
            continue;
        }
        app_zb_scene_dev_t *d = &p->devs[p->ndev++];
        d->short_addr = t[i].short_addr;
        d->room = (uint8_t)t[i].room;
        d->slot = (uint8_t)t[i].slot;
        d->level = 80;
        d->hue_q = app_zigbee_scene_hue_deg_to_q(40);
        d->sat = 40;
        d->ep = 0;
        if (is_sensor(t[i].type)) {
            /* Sensors start unlinked — user勾选门磁/环境 as trigger sources. */
            d->flags = 0;
            continue;
        }
        bool on = true;
        uint8_t level = 80;
        uint8_t hue_q = app_zigbee_scene_hue_deg_to_q(40);
        uint8_t sat = 40;
        if (strcmp(id, "away") == 0) {
            on = false;
            level = 0;
        } else if (strcmp(id, "sleep") == 0) {
            on = (t[i].type == HUB_W_DIMMER || t[i].type == HUB_W_RGB);
            level = 20;
            hue_q = app_zigbee_scene_hue_deg_to_q(30); /* 暗棕 */
            sat = 70;
        } else if (strcmp(id, "movie") == 0) {
            on = true;
            level = 20;
            hue_q = app_zigbee_scene_hue_deg_to_q(250);
            sat = 60;
        } else if (strcmp(id, "guest") == 0) {
            on = true;
            level = 90;
        } else if (strcmp(id, "eco") == 0) {
            on = true;
            level = 30;
        }
        d->flags = APP_ZB_SCENE_DEV_LINKED | (on ? APP_ZB_SCENE_DEV_ON : 0);
        d->level = level;
        d->hue_q = hue_q;
        d->sat = sat;
    }

    /* Useful defaults: 回家 ← 门磁开；影院 ← 有人（默认关自动） */
    if (strcmp(id, "home") == 0) {
        p->auto_en = 1;
        p->trig = (uint8_t)APP_ZB_SCENE_TRIG_CONTACT_OPEN;
    } else if (strcmp(id, "away") == 0) {
        p->auto_en = 0;
        p->trig = (uint8_t)APP_ZB_SCENE_TRIG_CONTACT_CLOSE;
    } else if (strcmp(id, "movie") == 0) {
        p->auto_en = 0;
        p->trig = (uint8_t)APP_ZB_SCENE_TRIG_MOTION_ON;
    } else if (strcmp(id, "eco") == 0) {
        p->auto_en = 0;
        p->trig = (uint8_t)APP_ZB_SCENE_TRIG_TEMP_GT;
        p->thr = 28;
    }
}

static void seed_defaults(void)
{
    for (size_t i = 0; i < APP_ZB_SCENE_COUNT; i++) {
        seed_one(&s_packs[i], k_ids[i]);
    }
}

static void load_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(SCENE_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    memset(&s_nvs_blob, 0, sizeof(s_nvs_blob));
    size_t need = sizeof(s_nvs_blob);
    esp_err_t err = nvs_get_blob(h, SCENE_NVS_KEY, &s_nvs_blob, &need);
    nvs_close(h);
    if (err != ESP_OK || need < 4 || s_nvs_blob.ver != SCENE_NVS_VER ||
        s_nvs_blob.count == 0 || s_nvs_blob.count > APP_ZB_SCENE_COUNT) {
        return;
    }
    memset(s_packs, 0, sizeof(s_packs));
    for (uint8_t i = 0; i < s_nvs_blob.count && i < APP_ZB_SCENE_COUNT; i++) {
        s_packs[i] = s_nvs_blob.packs[i];
        if (s_packs[i].id[0] == '\0') {
            strncpy(s_packs[i].id, k_ids[i], sizeof(s_packs[i].id) - 1);
        }
    }
    /*
     * Ensure builtin ids exist. Do NOT call app_zigbee_scene_find() here —
     * find() auto-calls init() while s_inited is still false → infinite
     * recursion → zb_boot / main stack overflow.
     */
    for (size_t i = 0; i < APP_ZB_SCENE_COUNT; i++) {
        bool have = false;
        for (size_t j = 0; j < APP_ZB_SCENE_COUNT; j++) {
            if (s_packs[j].id[0] &&
                strncmp(s_packs[j].id, k_ids[i], APP_ZB_SCENE_ID_MAX) == 0) {
                have = true;
                break;
            }
        }
        if (!have) {
            seed_one(&s_packs[i], k_ids[i]);
        }
    }
    ESP_LOGI(TAG, "loaded %u scene pack(s) from NVS", (unsigned)s_nvs_blob.count);
}

esp_err_t app_zigbee_scene_save(void)
{
    /* Rare sync path (init / explicit). Prefer flush → bg worker. */
    return scene_save_now();
}

esp_err_t app_zigbee_scene_flush(void)
{
    if (!s_nvs_dirty) {
        return ESP_OK;
    }
    /* Non-blocking: UI must not wait on nvs_commit. */
    scene_save_schedule();
    return ESP_OK;
}

esp_err_t app_zigbee_scene_init(void)
{
    if (s_inited) {
        return ESP_OK;
    }
    if (s_init_busy) {
        return ESP_OK; /* re-entrant guard */
    }
    s_init_busy = true;
    seed_defaults();
    load_nvs();
    scene_persist_ensure_task();
    /* If NVS empty, persist seeded packs once (before UI runs — sync OK). */
    {
        nvs_handle_t h;
        if (nvs_open(SCENE_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
            (void)scene_save_now();
        } else {
            nvs_close(h);
        }
    }
    s_inited = true;
    s_init_busy = false;
    strncpy(s_edit_id, k_ids[0], sizeof(s_edit_id) - 1);
    app_zigbee_scene_sync_map();
    ESP_LOGI(TAG, "scene packs ready (%u)", (unsigned)APP_ZB_SCENE_COUNT);
    return ESP_OK;
}

size_t app_zigbee_scene_count(void)
{
    return APP_ZB_SCENE_COUNT;
}

const char *app_zigbee_scene_builtin_id(size_t index)
{
    return (index < APP_ZB_SCENE_COUNT) ? k_ids[index] : NULL;
}

const app_zb_scene_pack_t *app_zigbee_scene_at(size_t index)
{
    if (!s_inited && !s_init_busy) {
        (void)app_zigbee_scene_init();
    }
    return (index < APP_ZB_SCENE_COUNT) ? &s_packs[index] : NULL;
}

app_zb_scene_pack_t *app_zigbee_scene_get_mut(size_t index)
{
    if (!s_inited && !s_init_busy) {
        (void)app_zigbee_scene_init();
    }
    return (index < APP_ZB_SCENE_COUNT) ? &s_packs[index] : NULL;
}

const app_zb_scene_pack_t *app_zigbee_scene_find(const char *id)
{
    if (!id || !id[0]) {
        return NULL;
    }
    if (!s_inited && !s_init_busy) {
        (void)app_zigbee_scene_init();
    }
    for (size_t i = 0; i < APP_ZB_SCENE_COUNT; i++) {
        if (strncmp(s_packs[i].id, id, APP_ZB_SCENE_ID_MAX) == 0) {
            return &s_packs[i];
        }
    }
    return NULL;
}

app_zb_scene_pack_t *app_zigbee_scene_find_mut(const char *id)
{
    return (app_zb_scene_pack_t *)app_zigbee_scene_find(id);
}

void app_zigbee_scene_edit_set(const char *id)
{
    if (!id) {
        return;
    }
    strncpy(s_edit_id, id, sizeof(s_edit_id) - 1);
    s_edit_id[sizeof(s_edit_id) - 1] = '\0';
}

const char *app_zigbee_scene_edit_id(void)
{
    return s_edit_id;
}

static int pack_index(const app_zb_scene_pack_t *p)
{
    if (!p) {
        return -1;
    }
    for (size_t i = 0; i < APP_ZB_SCENE_COUNT; i++) {
        if (&s_packs[i] == p) {
            return (int)i;
        }
    }
    return -1;
}

static bool pack_has_linked_actuator(const app_zb_scene_pack_t *p)
{
    for (uint8_t i = 0; i < p->ndev; i++) {
        if (!(p->devs[i].flags & APP_ZB_SCENE_DEV_LINKED)) {
            continue;
        }
        const app_zigbee_binding_t *b =
            app_zigbee_map_find((int)p->devs[i].room, (int)p->devs[i].slot);
        if (b && is_actuator(b->type)) {
            return true;
        }
        hub_widget_t *w = hub_model_widget_by_slot((int)p->devs[i].room, (int)p->devs[i].slot);
        if (w && is_actuator(w->type)) {
            return true;
        }
    }
    return false;
}

static bool sensor_type_matches_filter(hub_wtype_t t, hub_wtype_t filter)
{
    if (t == filter) {
        return true;
    }
    /* Door contacts are often OEM-classified as presence/motion — treat both as binary. */
    if ((filter == HUB_W_CONTACT || filter == HUB_W_MOTION) &&
        (t == HUB_W_CONTACT || t == HUB_W_MOTION)) {
        return true;
    }
    return false;
}

static bool sensor_source_ok(const app_zb_scene_pack_t *p, hub_wtype_t want_type, int room,
                             int slot)
{
    bool any_filter = false;
    for (uint8_t i = 0; i < p->ndev; i++) {
        if (!(p->devs[i].flags & APP_ZB_SCENE_DEV_LINKED)) {
            continue;
        }
        const app_zigbee_binding_t *b =
            app_zigbee_map_find((int)p->devs[i].room, (int)p->devs[i].slot);
        hub_wtype_t t = b ? b->type : HUB_W_TYPE_COUNT;
        if (!b) {
            hub_widget_t *w =
                hub_model_widget_by_slot((int)p->devs[i].room, (int)p->devs[i].slot);
            if (w) {
                t = w->type;
            }
        }
        if (!sensor_type_matches_filter(t, want_type)) {
            continue;
        }
        any_filter = true;
        if ((int)p->devs[i].room == room && (int)p->devs[i].slot == slot) {
            return true;
        }
    }
    /* No sensor of this type linked → accept any (room filter still applies). */
    return !any_filter;
}

static bool trig_matches_binary(uint8_t pack_trig, bool active, hub_wtype_t sensor_type)
{
    /* Primary: exact contact/motion mapping. */
    if (sensor_type == HUB_W_CONTACT) {
        if (active && pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_CONTACT_OPEN) {
            return true;
        }
        if (!active && pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_CONTACT_CLOSE) {
            return true;
        }
    } else if (sensor_type == HUB_W_MOTION) {
        if (active && pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_MOTION_ON) {
            return true;
        }
        if (!active && pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_MOTION_OFF) {
            return true;
        }
    }
    /*
     * Cross-match: misclassified 门磁(as 人体) still fires 门磁开/关 scenes,
     * and vice versa. Binary open/close is what the user means.
     */
    if (sensor_type == HUB_W_CONTACT || sensor_type == HUB_W_MOTION) {
        if (active && (pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_CONTACT_OPEN ||
                       pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_MOTION_ON)) {
            return true;
        }
        if (!active && (pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_CONTACT_CLOSE ||
                        pack_trig == (uint8_t)APP_ZB_SCENE_TRIG_MOTION_OFF)) {
            return true;
        }
    }
    return false;
}

esp_err_t app_zigbee_scene_run(const char *id)
{
    if (!s_inited) {
        (void)app_zigbee_scene_init();
    }
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        hub_model_apply_scene(id);
        (void)app_bus_bridge_sync_scene();
        return ESP_OK;
    }

    hub_model_t *m = hub_model();
    if (m && id) {
        strncpy(m->active_scene, id, sizeof(m->active_scene) - 1);
        m->active_scene[sizeof(m->active_scene) - 1] = '\0';
    }

    if (!pack_has_linked_actuator(p)) {
        hub_model_apply_scene(id);
        (void)app_bus_bridge_sync_scene();
        return ESP_OK;
    }

    /* Refresh room/slot cache before applying (map may have compacted). */
    app_zigbee_scene_sync_map();
    p = app_zigbee_scene_find(id);
    if (!p) {
        return ESP_ERR_NOT_FOUND;
    }

    /* Reserve air before enqueue so polls/identify do not interleave the burst. */
    app_bus_bridge_hold_air(0); /* default scene hold (~6s) */

    bool any = false;
    for (uint8_t i = 0; i < p->ndev; i++) {
        const app_zb_scene_dev_t *d = &p->devs[i];
        if (!(d->flags & APP_ZB_SCENE_DEV_LINKED)) {
            continue;
        }
        const app_zigbee_binding_t *b = NULL;
        if (d->short_addr != 0) {
            b = app_zigbee_map_find_by_addr(d->short_addr, 0);
        }
        if (!b) {
            b = app_zigbee_map_find((int)d->room, (int)d->slot);
        }
        if (!b || !b->enabled || b->short_addr == 0) {
            continue;
        }
        hub_widget_t *w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
        if (!w || !w->enabled || !is_actuator(w->type)) {
            continue;
        }
        const bool on = (d->flags & APP_ZB_SCENE_DEV_ON) != 0;
        w->on = on;
        if (w->type == HUB_W_DIMMER || w->type == HUB_W_RGB) {
            w->level = on ? (d->level ? d->level : 80) : 0;
        }
        if (w->type == HUB_W_RGB && on) {
            w->hue = app_zigbee_scene_hue_q_to_deg(d->hue_q);
            w->sat = d->sat ? d->sat : 80;
        }
        if (app_bus_bridge_notify_widget_ep((int)b->room, (int)b->slot, d->ep)) {
            any = true;
        }
    }
    hub_model_sync_legacy();
    if (m) {
        hub_model_toast(m->settings.lang_zh ? "情景已应用" : "Scene applied");
    }
    ESP_LOGI(TAG, "run scene '%s' linked=%s", id, any ? "ok" : "none");
    return ESP_OK;
}

esp_err_t app_zigbee_scene_set_auto(const char *id, bool en)
{
    app_zb_scene_pack_t *p = app_zigbee_scene_find_mut(id);
    if (!p) {
        return ESP_ERR_NOT_FOUND;
    }
    portENTER_CRITICAL(&s_packs_mux);
    p->auto_en = en ? 1 : 0;
    portEXIT_CRITICAL(&s_packs_mux);
    scene_save_schedule(); /* RAM first; NVS on bg worker */
    return ESP_OK;
}

esp_err_t app_zigbee_scene_set_trig(const char *id, app_zb_scene_trig_t trig, int16_t thr)
{
    app_zb_scene_pack_t *p = app_zigbee_scene_find_mut(id);
    if (!p) {
        return ESP_ERR_NOT_FOUND;
    }
    portENTER_CRITICAL(&s_packs_mux);
    p->trig = (uint8_t)trig;
    p->thr = thr;
    portEXIT_CRITICAL(&s_packs_mux);
    scene_save_schedule();
    return ESP_OK;
}

esp_err_t app_zigbee_scene_set_dev_ex(const char *id, int room, int slot, bool linked, bool on,
                                      uint8_t level, uint8_t hue_q, uint8_t sat, uint8_t ep)
{
    app_zb_scene_pack_t *p = app_zigbee_scene_find_mut(id);
    if (!p || room < 0 || slot < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    uint16_t addr = map_addr_at(room, slot);
    portENTER_CRITICAL(&s_packs_mux);
    int idx = find_dev(p, room, slot);
    if (idx < 0) {
        if (p->ndev >= APP_ZB_SCENE_DEVS) {
            portEXIT_CRITICAL(&s_packs_mux);
            return ESP_ERR_NO_MEM;
        }
        idx = (int)p->ndev++;
        p->devs[idx].hue_q = hue_q;
        p->devs[idx].sat = sat;
        p->devs[idx].ep = ep;
    }
    p->devs[idx].short_addr = addr;
    p->devs[idx].room = (uint8_t)room;
    p->devs[idx].slot = (uint8_t)slot;
    p->devs[idx].flags = (linked ? APP_ZB_SCENE_DEV_LINKED : 0) | (on ? APP_ZB_SCENE_DEV_ON : 0);
    p->devs[idx].level = level;
    p->devs[idx].hue_q = hue_q;
    p->devs[idx].sat = sat > 100 ? 100 : sat;
    p->devs[idx].ep = ep;
    portEXIT_CRITICAL(&s_packs_mux);
    scene_save_schedule();
    return ESP_OK;
}

void app_zigbee_scene_sync_map(void)
{
    if (!s_inited) {
        return;
    }
    size_t n = 0;
    const app_zigbee_binding_t *t = app_zigbee_map_table(&n);
    bool dirty = false;

    for (size_t pi = 0; pi < APP_ZB_SCENE_COUNT; pi++) {
        app_zb_scene_pack_t *p = &s_packs[pi];
        /* Drop / remap existing rows by NWK address. */
        uint8_t w = 0;
        for (uint8_t i = 0; i < p->ndev; i++) {
            app_zb_scene_dev_t d = p->devs[i];
            const app_zigbee_binding_t *b = NULL;
            if (d.short_addr != 0) {
                b = app_zigbee_map_find_by_addr(d.short_addr, 0);
            }
            if (!b && d.short_addr == 0) {
                b = app_zigbee_map_find((int)d.room, (int)d.slot);
                if (b && b->short_addr != 0) {
                    d.short_addr = b->short_addr;
                }
            }
            if (!b || !b->enabled || b->short_addr == 0) {
                dirty = true;
                continue; /* device gone */
            }
            if (d.room != (uint8_t)b->room || d.slot != (uint8_t)b->slot ||
                d.short_addr != b->short_addr) {
                d.room = (uint8_t)b->room;
                d.slot = (uint8_t)b->slot;
                d.short_addr = b->short_addr;
                dirty = true;
            }
            p->devs[w++] = d;
        }
        if (w != p->ndev) {
            dirty = true;
            p->ndev = w;
        }
        /* Attach new map devices not yet in this pack (unlinked). */
        for (size_t i = 0; i < n && p->ndev < APP_ZB_SCENE_DEVS; i++) {
            if (!t[i].enabled || t[i].short_addr == 0) {
                continue;
            }
            if (!is_actuator(t[i].type) && !is_sensor(t[i].type)) {
                continue;
            }
            if (find_dev_by_addr(p, t[i].short_addr) >= 0) {
                continue;
            }
            app_zb_scene_dev_t *d = &p->devs[p->ndev++];
            memset(d, 0, sizeof(*d));
            d->short_addr = t[i].short_addr;
            d->room = (uint8_t)t[i].room;
            d->slot = (uint8_t)t[i].slot;
            d->level = 80;
            d->hue_q = app_zigbee_scene_hue_deg_to_q(40);
            d->sat = 40;
            d->ep = 0;
            d->flags = 0; /* user must link explicitly */
            dirty = true;
        }
    }
    if (dirty) {
        scene_save_schedule(); /* bg — never stall LVGL/rebuild_model */
        ESP_LOGI(TAG, "sync_map: scene packs remapped to current map");
    }
}

esp_err_t app_zigbee_scene_set_dev(const char *id, int room, int slot, bool linked, bool on,
                                   uint8_t level)
{
    uint8_t hue_q = app_zigbee_scene_dev_hue_q(id, room, slot);
    uint8_t sat = app_zigbee_scene_dev_sat(id, room, slot);
    uint8_t ep = app_zigbee_scene_dev_ep(id, room, slot);
    return app_zigbee_scene_set_dev_ex(id, room, slot, linked, on, level, hue_q, sat, ep);
}

bool app_zigbee_scene_dev_linked(const char *id, int room, int slot)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        return false;
    }
    int idx = find_dev((app_zb_scene_pack_t *)p, room, slot);
    return idx >= 0 && (p->devs[idx].flags & APP_ZB_SCENE_DEV_LINKED) != 0;
}

bool app_zigbee_scene_dev_on(const char *id, int room, int slot)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        return true;
    }
    int idx = find_dev((app_zb_scene_pack_t *)p, room, slot);
    if (idx < 0) {
        return true;
    }
    return (p->devs[idx].flags & APP_ZB_SCENE_DEV_ON) != 0;
}

uint8_t app_zigbee_scene_dev_level(const char *id, int room, int slot)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        return 80;
    }
    int idx = find_dev((app_zb_scene_pack_t *)p, room, slot);
    if (idx < 0) {
        return 80;
    }
    return p->devs[idx].level ? p->devs[idx].level : 80;
}

uint8_t app_zigbee_scene_dev_hue_q(const char *id, int room, int slot)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        return app_zigbee_scene_hue_deg_to_q(40);
    }
    int idx = find_dev((app_zb_scene_pack_t *)p, room, slot);
    if (idx < 0) {
        return app_zigbee_scene_hue_deg_to_q(40);
    }
    return p->devs[idx].hue_q;
}

uint8_t app_zigbee_scene_dev_sat(const char *id, int room, int slot)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        return 40;
    }
    int idx = find_dev((app_zb_scene_pack_t *)p, room, slot);
    if (idx < 0) {
        return 40;
    }
    return p->devs[idx].sat ? p->devs[idx].sat : 40;
}

uint8_t app_zigbee_scene_dev_ep(const char *id, int room, int slot)
{
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (!p) {
        return 0;
    }
    int idx = find_dev((app_zb_scene_pack_t *)p, room, slot);
    if (idx < 0) {
        return 0;
    }
    return p->devs[idx].ep;
}

void app_zigbee_scene_link_stats(const char *id, int *out_acts, int *out_sensors)
{
    int a = 0, s = 0;
    const app_zb_scene_pack_t *p = app_zigbee_scene_find(id);
    if (p) {
        for (uint8_t i = 0; i < p->ndev; i++) {
            if (!(p->devs[i].flags & APP_ZB_SCENE_DEV_LINKED)) {
                continue;
            }
            const app_zigbee_binding_t *b =
                app_zigbee_map_find((int)p->devs[i].room, (int)p->devs[i].slot);
            hub_wtype_t t = b ? b->type : HUB_W_TYPE_COUNT;
            if (!b) {
                hub_widget_t *w =
                    hub_model_widget_by_slot((int)p->devs[i].room, (int)p->devs[i].slot);
                if (w) {
                    t = w->type;
                }
            }
            if (is_actuator(t)) {
                a++;
            } else if (is_sensor(t)) {
                s++;
            }
        }
    }
    if (out_acts) {
        *out_acts = a;
    }
    if (out_sensors) {
        *out_sensors = s;
    }
}

const char *app_zigbee_scene_trig_label(app_zb_scene_trig_t trig, bool zh)
{
    switch (trig) {
    case APP_ZB_SCENE_TRIG_NONE:
        return zh ? "无自动" : "Manual";
    case APP_ZB_SCENE_TRIG_CONTACT_OPEN:
        return zh ? "门磁开" : "Contact open";
    case APP_ZB_SCENE_TRIG_CONTACT_CLOSE:
        return zh ? "门磁关" : "Contact close";
    case APP_ZB_SCENE_TRIG_MOTION_ON:
        return zh ? "有人" : "Presence";
    case APP_ZB_SCENE_TRIG_MOTION_OFF:
        return zh ? "无人" : "Clear";
    case APP_ZB_SCENE_TRIG_TEMP_GT:
        return zh ? "温度>" : "Temp >";
    case APP_ZB_SCENE_TRIG_TEMP_LT:
        return zh ? "温度<" : "Temp <";
    case APP_ZB_SCENE_TRIG_RH_GT:
        return zh ? "湿度>" : "RH >";
    case APP_ZB_SCENE_TRIG_RH_LT:
        return zh ? "湿度<" : "RH <";
    default:
        return zh ? "触发" : "Trig";
    }
}

static void fire_pack(app_zb_scene_pack_t *p)
{
    int idx = pack_index(p);
    if (idx < 0) {
        return;
    }
    TickType_t now = xTaskGetTickCount();
    if (s_last_fire[idx] != 0 &&
        (now - s_last_fire[idx]) < pdMS_TO_TICKS(SCENE_DEBOUNCE_MS)) {
        ESP_LOGI(TAG, "auto-fire '%s' debounce", p->id);
        return;
    }
    /* Same scene already applied — skip redundant TX storm (motion re-alarm). */
    hub_model_t *m = hub_model();
    if (m && m->active_scene[0] && strcmp(m->active_scene, p->id) == 0) {
        s_last_fire[idx] = now;
        ESP_LOGI(TAG, "auto-fire '%s' skip — already active", p->id);
        return;
    }
    s_last_fire[idx] = now;
    ESP_LOGI(TAG, "auto-fire scene '%s' trig=%u", p->id, (unsigned)p->trig);
    (void)app_zigbee_scene_run(p->id);
    hub_model_toast(m && m->settings.lang_zh ? hub_model_scene_label(p->id)
                                             : hub_model_scene_label(p->id));
    (void)gui_task_post_lvgl(ui_refresh_cb, NULL);
}

void app_zigbee_scene_on_sensor(hub_wtype_t type, int room, int slot, bool active)
{
    if (!s_inited) {
        (void)app_zigbee_scene_init();
    }
    if (type != HUB_W_CONTACT && type != HUB_W_MOTION) {
        return;
    }
    hub_wtype_t filter_type = type;

    ESP_LOGI(TAG, "sensor evt type=%d(%s) room=%d slot=%d active=%d", (int)type,
             type == HUB_W_CONTACT ? "contact" : "motion", room, slot, (int)active);

    bool any_match = false;
    bool any_auto = false;
    for (size_t i = 0; i < APP_ZB_SCENE_COUNT; i++) {
        app_zb_scene_pack_t *p = &s_packs[i];
        if (!p->auto_en) {
            continue;
        }
        any_auto = true;
        if (!trig_matches_binary(p->trig, active, type)) {
            continue;
        }
        if (p->trig_room >= 0 && (int)p->trig_room != room) {
            ESP_LOGD(TAG, "skip '%s': room filter", p->id);
            continue;
        }
        if (!sensor_source_ok(p, filter_type, room, slot)) {
            ESP_LOGW(TAG, "skip '%s': linked sensor filter miss", p->id);
            continue;
        }
        if (!pack_has_linked_actuator(p)) {
            ESP_LOGW(TAG, "skip '%s': no linked lights/switches (勾选灯为目标)", p->id);
            /* Still run — legacy apply_scene fallback inside run(). */
        }
        any_match = true;
        fire_pack(p);
    }
    if (!any_match) {
        ESP_LOGW(TAG,
                 "no scene fired: need 自动=开 + 触发=门磁开/关或有人/无人 + 勾选灯; "
                 "device type now=%s",
                 type == HUB_W_CONTACT ? "contact" : "motion/presence");
        if (!any_auto) {
            ESP_LOGW(TAG, "hint: all scene packs have 自动=关");
        }
    }
}

void app_zigbee_scene_on_climate(int temp_c, int rh)
{
    if (!s_inited) {
        (void)app_zigbee_scene_init();
    }
    const bool temp_changed = (s_last_temp == INT16_MIN) || (temp_c != s_last_temp);
    const bool rh_changed = (s_last_rh < 0) || (rh != s_last_rh);
    s_last_temp = (int16_t)temp_c;
    s_last_rh = (int16_t)rh;

    for (size_t i = 0; i < APP_ZB_SCENE_COUNT; i++) {
        app_zb_scene_pack_t *p = &s_packs[i];
        if (!p->auto_en) {
            continue;
        }
        bool cross = false;
        bool side_hot = false;
        switch (p->trig) {
        case APP_ZB_SCENE_TRIG_TEMP_GT:
            if (!temp_changed) {
                continue;
            }
            side_hot = temp_c > p->thr;
            cross = side_hot && s_env_side[i] != 2;
            break;
        case APP_ZB_SCENE_TRIG_TEMP_LT:
            if (!temp_changed) {
                continue;
            }
            side_hot = temp_c < p->thr;
            cross = side_hot && s_env_side[i] != 2;
            break;
        case APP_ZB_SCENE_TRIG_RH_GT:
            if (!rh_changed) {
                continue;
            }
            side_hot = rh > p->thr;
            cross = side_hot && s_env_side[i] != 2;
            break;
        case APP_ZB_SCENE_TRIG_RH_LT:
            if (!rh_changed) {
                continue;
            }
            side_hot = rh < p->thr;
            cross = side_hot && s_env_side[i] != 2;
            break;
        default:
            continue;
        }
        s_env_side[i] = side_hot ? 2 : 1;
        if (cross) {
            fire_pack(p);
        }
    }
}

#else /* !ZIGBEE_GW */

esp_err_t app_zigbee_scene_init(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_scene_save(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_scene_flush(void)
{
    return ESP_OK;
}
size_t app_zigbee_scene_count(void)
{
    return 0;
}
const app_zb_scene_pack_t *app_zigbee_scene_at(size_t index)
{
    (void)index;
    return NULL;
}
app_zb_scene_pack_t *app_zigbee_scene_get_mut(size_t index)
{
    (void)index;
    return NULL;
}
const app_zb_scene_pack_t *app_zigbee_scene_find(const char *id)
{
    (void)id;
    return NULL;
}
app_zb_scene_pack_t *app_zigbee_scene_find_mut(const char *id)
{
    (void)id;
    return NULL;
}
const char *app_zigbee_scene_builtin_id(size_t index)
{
    (void)index;
    return NULL;
}
void app_zigbee_scene_edit_set(const char *id)
{
    (void)id;
}
const char *app_zigbee_scene_edit_id(void)
{
    return "home";
}
esp_err_t app_zigbee_scene_run(const char *id)
{
    if (id) {
        hub_model_apply_scene(id);
    }
    return ESP_OK;
}
esp_err_t app_zigbee_scene_set_auto(const char *id, bool en)
{
    (void)id;
    (void)en;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_scene_set_trig(const char *id, app_zb_scene_trig_t trig, int16_t thr)
{
    (void)id;
    (void)trig;
    (void)thr;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_scene_set_dev(const char *id, int room, int slot, bool linked, bool on,
                                   uint8_t level)
{
    (void)id;
    (void)room;
    (void)slot;
    (void)linked;
    (void)on;
    (void)level;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_scene_set_dev_ex(const char *id, int room, int slot, bool linked, bool on,
                                      uint8_t level, uint8_t hue_q, uint8_t sat, uint8_t ep)
{
    (void)id;
    (void)room;
    (void)slot;
    (void)linked;
    (void)on;
    (void)level;
    (void)hue_q;
    (void)sat;
    (void)ep;
    return ESP_ERR_NOT_SUPPORTED;
}
bool app_zigbee_scene_dev_linked(const char *id, int room, int slot)
{
    (void)id;
    (void)room;
    (void)slot;
    return false;
}
bool app_zigbee_scene_dev_on(const char *id, int room, int slot)
{
    (void)id;
    (void)room;
    (void)slot;
    return false;
}
uint8_t app_zigbee_scene_dev_level(const char *id, int room, int slot)
{
    (void)id;
    (void)room;
    (void)slot;
    return 0;
}
uint8_t app_zigbee_scene_dev_hue_q(const char *id, int room, int slot)
{
    (void)id;
    (void)room;
    (void)slot;
    return 0;
}
uint8_t app_zigbee_scene_dev_sat(const char *id, int room, int slot)
{
    (void)id;
    (void)room;
    (void)slot;
    return 0;
}
uint8_t app_zigbee_scene_dev_ep(const char *id, int room, int slot)
{
    (void)id;
    (void)room;
    (void)slot;
    return 0;
}
void app_zigbee_scene_link_stats(const char *id, int *out_acts, int *out_sensors)
{
    (void)id;
    if (out_acts) {
        *out_acts = 0;
    }
    if (out_sensors) {
        *out_sensors = 0;
    }
}
void app_zigbee_scene_on_sensor(hub_wtype_t type, int room, int slot, bool active)
{
    (void)type;
    (void)room;
    (void)slot;
    (void)active;
}
void app_zigbee_scene_on_climate(int temp_c, int rh)
{
    (void)temp_c;
    (void)rh;
}
const char *app_zigbee_scene_trig_label(app_zb_scene_trig_t trig, bool zh)
{
    (void)trig;
    return zh ? "—" : "-";
}

#endif
