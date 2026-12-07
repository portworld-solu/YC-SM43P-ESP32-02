#include "app_zigbee_auto.h"

#include "app_bus_bridge.h"
#include "gui_task.h"
#include "hub_model.h"
#include "hub_ui.h"
#include "sdkconfig.h"

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "nvs.h"

#include <string.h>

#if defined(CONFIG_APP_ENABLE_ZIGBEE_GW) && CONFIG_APP_ENABLE_ZIGBEE_GW

static const char *TAG = "zb_auto";

#define AUTO_NVS_NS "zb_auto"
#define AUTO_NVS_KEY "rules"
#define AUTO_NVS_VER 2
#define AUTO_DEBOUNCE_MS 1200

typedef struct __attribute__((packed)) {
    uint8_t ver;
    uint8_t count;
    uint8_t reserved[2];
    app_zb_auto_rule_t rules[APP_ZB_AUTO_MAX];
} auto_nvs_blob_t;

static app_zb_auto_rule_t s_rules[APP_ZB_AUTO_MAX];
static auto_nvs_blob_t s_nvs_blob;
static size_t s_n;
static bool s_inited;
static TickType_t s_last_fire[APP_ZB_AUTO_MAX];

static void auto_ui_refresh_cb(void *arg)
{
    (void)arg;
    hub_ui_refresh();
}

static void seed_defaults(void)
{
    memset(s_rules, 0, sizeof(s_rules));
    s_n = 0;

    /* v2: legacy global rules stay off — per-scene packs own automation. */
    s_rules[s_n++] = (app_zb_auto_rule_t){
        .enabled = false,
        .trig = APP_ZB_AUTO_TRIG_CONTACT_OPEN,
        .act = APP_ZB_AUTO_ACT_ALL_ON,
        .room = -1,
    };
    s_rules[s_n++] = (app_zb_auto_rule_t){
        .enabled = false,
        .trig = APP_ZB_AUTO_TRIG_MOTION_ON,
        .act = APP_ZB_AUTO_ACT_ROOM_ON,
        .room = -1,
    };
    s_rules[s_n++] = (app_zb_auto_rule_t){
        .enabled = false,
        .trig = APP_ZB_AUTO_TRIG_CONTACT_CLOSE,
        .act = APP_ZB_AUTO_ACT_ROOM_OFF,
        .room = -1,
    };
}

static void load_nvs(void)
{
    nvs_handle_t h;
    if (nvs_open(AUTO_NVS_NS, NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    memset(&s_nvs_blob, 0, sizeof(s_nvs_blob));
    size_t need = sizeof(s_nvs_blob);
    esp_err_t err = nvs_get_blob(h, AUTO_NVS_KEY, &s_nvs_blob, &need);
    nvs_close(h);
    if (err != ESP_OK || need < 4 || s_nvs_blob.ver != AUTO_NVS_VER ||
        s_nvs_blob.count > APP_ZB_AUTO_MAX) {
        return;
    }
    memcpy(s_rules, s_nvs_blob.rules, sizeof(s_rules));
    s_n = s_nvs_blob.count;
    ESP_LOGI(TAG, "loaded %u automation rule(s) from NVS", (unsigned)s_n);
}

esp_err_t app_zigbee_auto_save(void)
{
    nvs_handle_t h;
    if (nvs_open(AUTO_NVS_NS, NVS_READWRITE, &h) != ESP_OK) {
        return ESP_FAIL;
    }
    memset(&s_nvs_blob, 0, sizeof(s_nvs_blob));
    s_nvs_blob.ver = AUTO_NVS_VER;
    s_nvs_blob.count = (uint8_t)s_n;
    memcpy(s_nvs_blob.rules, s_rules, sizeof(s_rules));
    esp_err_t err = nvs_set_blob(h, AUTO_NVS_KEY, &s_nvs_blob, sizeof(s_nvs_blob));
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    nvs_close(h);
    return err;
}

esp_err_t app_zigbee_auto_init(void)
{
    if (s_inited) {
        return ESP_OK;
    }
    seed_defaults();
    load_nvs();
    if (s_n == 0) {
        seed_defaults();
        (void)app_zigbee_auto_save();
    }
    s_inited = true;
    ESP_LOGI(TAG, "automation ready (%u rules)", (unsigned)s_n);
    return ESP_OK;
}

size_t app_zigbee_auto_count(void)
{
    return s_n;
}

const app_zb_auto_rule_t *app_zigbee_auto_at(size_t index)
{
    if (index >= s_n) {
        return NULL;
    }
    return &s_rules[index];
}

esp_err_t app_zigbee_auto_set_enabled(size_t index, bool enabled)
{
    if (index >= s_n) {
        return ESP_ERR_INVALID_ARG;
    }
    s_rules[index].enabled = enabled;
    return app_zigbee_auto_save();
}

const char *app_zigbee_auto_rule_label(const app_zb_auto_rule_t *r, bool zh)
{
    if (!r) {
        return zh ? "—" : "-";
    }
    switch (r->trig) {
    case APP_ZB_AUTO_TRIG_CONTACT_OPEN:
        if (r->act == APP_ZB_AUTO_ACT_ALL_ON) {
            return zh ? "门磁开→全屋开" : "Contact→all on";
        }
        if (r->act == APP_ZB_AUTO_ACT_ROOM_ON) {
            return zh ? "门磁开→本房开" : "Contact→room on";
        }
        break;
    case APP_ZB_AUTO_TRIG_CONTACT_CLOSE:
        return zh ? "门磁关→本房关" : "Contact→room off";
    case APP_ZB_AUTO_TRIG_MOTION_ON:
        return zh ? "有人→本房开" : "Presence→room on";
    case APP_ZB_AUTO_TRIG_MOTION_OFF:
        return zh ? "无人→本房关" : "Clear→room off";
    default:
        break;
    }
    if (r->act == APP_ZB_AUTO_ACT_SCENE) {
        return zh ? "触发情景" : "Run scene";
    }
    return zh ? "自动化" : "Automation";
}

static void run_action(const app_zb_auto_rule_t *r, int sensor_room)
{
    int room = (r->room >= 0) ? (int)r->room : sensor_room;
    switch (r->act) {
    case APP_ZB_AUTO_ACT_ROOM_ON:
        if (room >= 0 && room < HUB_ROOM_COUNT) {
            (void)app_bus_bridge_room_lights(room, true);
            ESP_LOGI(TAG, "auto: room %d lights ON", room);
        }
        break;
    case APP_ZB_AUTO_ACT_ROOM_OFF:
        if (room >= 0 && room < HUB_ROOM_COUNT) {
            (void)app_bus_bridge_room_lights(room, false);
            ESP_LOGI(TAG, "auto: room %d lights OFF", room);
        }
        break;
    case APP_ZB_AUTO_ACT_ALL_ON:
        for (int rr = 0; rr < HUB_ROOM_COUNT; rr++) {
            (void)app_bus_bridge_room_lights(rr, true);
        }
        ESP_LOGI(TAG, "auto: ALL lights ON");
        break;
    case APP_ZB_AUTO_ACT_ALL_OFF:
        for (int rr = 0; rr < HUB_ROOM_COUNT; rr++) {
            (void)app_bus_bridge_room_lights(rr, false);
        }
        ESP_LOGI(TAG, "auto: ALL lights OFF");
        break;
    case APP_ZB_AUTO_ACT_SCENE:
        if (r->scene_id[0]) {
            hub_model_apply_scene(r->scene_id);
            (void)app_bus_bridge_sync_scene();
            ESP_LOGI(TAG, "auto: scene '%s'", r->scene_id);
        }
        break;
    default:
        break;
    }
}

void app_zigbee_auto_on_sensor(hub_wtype_t type, int room, bool active)
{
    if (!s_inited) {
        (void)app_zigbee_auto_init();
    }
    app_zb_auto_trig_t want;
    if (type == HUB_W_CONTACT) {
        want = active ? APP_ZB_AUTO_TRIG_CONTACT_OPEN : APP_ZB_AUTO_TRIG_CONTACT_CLOSE;
    } else if (type == HUB_W_MOTION) {
        want = active ? APP_ZB_AUTO_TRIG_MOTION_ON : APP_ZB_AUTO_TRIG_MOTION_OFF;
    } else {
        return;
    }

    TickType_t now = xTaskGetTickCount();
    for (size_t i = 0; i < s_n; i++) {
        app_zb_auto_rule_t *r = &s_rules[i];
        if (!r->enabled || r->trig != (uint8_t)want) {
            continue;
        }
        if (s_last_fire[i] != 0 &&
            (now - s_last_fire[i]) < pdMS_TO_TICKS(AUTO_DEBOUNCE_MS)) {
            continue;
        }
        s_last_fire[i] = now;
        run_action(r, room);
        hub_model_toast(app_zigbee_auto_rule_label(r, true));
        (void)gui_task_post_lvgl(auto_ui_refresh_cb, NULL);
    }
}

#else /* !ZIGBEE_GW */

esp_err_t app_zigbee_auto_init(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
void app_zigbee_auto_on_sensor(hub_wtype_t type, int room, bool active)
{
    (void)type;
    (void)room;
    (void)active;
}
size_t app_zigbee_auto_count(void)
{
    return 0;
}
const app_zb_auto_rule_t *app_zigbee_auto_at(size_t index)
{
    (void)index;
    return NULL;
}
esp_err_t app_zigbee_auto_set_enabled(size_t index, bool enabled)
{
    (void)index;
    (void)enabled;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_auto_save(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
const char *app_zigbee_auto_rule_label(const app_zb_auto_rule_t *r, bool zh)
{
    (void)r;
    return zh ? "—" : "-";
}

#endif
