#include "wifi_ha_mqtt_client.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_log.h"
#include "esp_timer.h"
#include "mqtt_client.h"
#include "sdkconfig.h"

#include "gui_task.h"
#include "hub_model.h"

#if !defined(CONFIG_APP_FEATURE_HA_MQTT) || !CONFIG_APP_FEATURE_HA_MQTT

esp_err_t wifi_ha_mqtt_client_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

void wifi_ha_mqtt_client_stop(void) {}
void wifi_ha_mqtt_client_schedule_sync(void) {}
bool wifi_ha_mqtt_client_is_started(void)
{
    return false;
}
bool wifi_ha_mqtt_client_user_enabled(void)
{
    return false;
}
void wifi_ha_mqtt_client_set_user_enabled(bool enable)
{
    (void)enable;
}

#else

#include "nvs.h"
#include "wifi_management.h"

static const char *TAG = "ha_mqtt";

#ifndef CONFIG_APP_HA_MQTT_URI
#define CONFIG_APP_HA_MQTT_URI "mqtt://homeassistant.local:1883"
#endif
#ifndef CONFIG_APP_HA_MQTT_DEVICE_ID
#define CONFIG_APP_HA_MQTT_DEVICE_ID "sm43p"
#endif
#ifndef CONFIG_APP_HA_MQTT_USER
#define CONFIG_APP_HA_MQTT_USER ""
#endif
#ifndef CONFIG_APP_HA_MQTT_PASSWORD
#define CONFIG_APP_HA_MQTT_PASSWORD ""
#endif

#define HA_KEEPALIVE_SEC 60
#define HA_SYNC_PERIOD_US (30ULL * 1000000ULL)
#define HA_DISC_PAYLOAD_MAX 1024
#define HA_TOPIC_MAX 192

#ifndef HUB_ROUTE_ROOM
#define HUB_ROUTE_ROOM 1
#endif

__attribute__((weak)) void hub_ui_refresh(void) {}
__attribute__((weak)) void hub_ui_go(int route)
{
    (void)route;
}
__attribute__((weak)) bool app_bus_bridge_notify_widget(int room, int slot)
{
    (void)room;
    (void)slot;
    return false;
}

static bool payload_is_on(const char *payload)
{
    return payload &&
           (strcmp(payload, "ON") == 0 || strcmp(payload, "on") == 0 ||
            strcmp(payload, "1") == 0 || strcmp(payload, "true") == 0 ||
            strcmp(payload, "OPEN") == 0 || strcmp(payload, "open") == 0 ||
            strcmp(payload, "cool") == 0 || strcmp(payload, "heat") == 0);
}

static bool s_started;
static bool s_user_enabled = true;
static bool s_user_pref_loaded;
static esp_mqtt_client_handle_t s_mqtt;

static void ha_mqtt_load_user_pref(void)
{
    if (s_user_pref_loaded) {
        return;
    }
    s_user_pref_loaded = true;
    nvs_handle_t h;
    if (nvs_open("hub_svc", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    uint8_t v = 1;
    if (nvs_get_u8(h, "ha_mqtt", &v) == ESP_OK) {
        s_user_enabled = (v != 0);
    }
    nvs_close(h);
}

static void ha_mqtt_save_user_pref(void)
{
    nvs_handle_t h;
    if (nvs_open("hub_svc", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_u8(h, "ha_mqtt", s_user_enabled ? 1 : 0);
    (void)nvs_commit(h);
    nvs_close(h);
}
static esp_timer_handle_t s_sync_timer;
static char s_dev[32];
static char s_topic_cmd[96];
static char s_topic_toast[96];
static char s_topic_scene[96];
static char s_topic_avail[96];
static char s_topic_armed[96];
static char s_topic_bri[96];
static char s_topic_pos[96];
static char s_topic_level[96];
static char s_topic_mode[96];
static char s_topic_temp[96];
static char s_topic_room[96];

typedef struct {
    int room;
    int slot;
    bool on;
    bool has_on;
    int level;
    bool has_level;
    char toast[HUB_TOAST_MAX];
    bool has_toast;
    char scene[HUB_SCENE_ID_MAX];
    bool has_scene;
    int route;
    bool has_route;
    bool armed;
    bool has_armed;
    int room_sel;
    bool has_room_sel;
    char climate_mode[8];
    bool has_climate_mode;
} ha_cmd_t;

static void publish_raw(const char *topic, const char *payload, int retain)
{
    if (!s_mqtt || !topic || !payload) {
        return;
    }
    int mid = esp_mqtt_client_publish(s_mqtt, topic, payload, 0, 1, retain);
    if (mid < 0) {
        ESP_LOGW(TAG, "publish fail topic=%s", topic);
    }
}

static void publish_availability(bool online)
{
    publish_raw(s_topic_avail, online ? "online" : "offline", 1);
}

/** HA Area / select 固定中文房间名（与 hub 默认四房一致，不随面板语言切换）。 */
static const char *ha_room_area_name(int room)
{
    static const char *names[HUB_ROOM_COUNT] = {"客厅", "主卧", "厨房", "书房"};
    if (room < 0 || room >= HUB_ROOM_COUNT) {
        return "房间";
    }
    return names[room];
}

static const char *mdi_for_wtype(hub_wtype_t t)
{
    switch (t) {
    case HUB_W_ONOFF:
        return "mdi:ceiling-light";
    case HUB_W_DIMMER:
        return "mdi:lightbulb-on";
    case HUB_W_CURTAIN:
        return "mdi:curtains";
    case HUB_W_SHUTTER:
        return "mdi:window-shutter";
    case HUB_W_CLIM:
        return "mdi:air-conditioner";
    case HUB_W_THERMO:
        return "mdi:radiator";
    case HUB_W_FAN:
        return "mdi:fan";
    case HUB_W_PLUG:
        return "mdi:power-socket-eu";
    default:
        return "mdi:toggle-switch";
    }
}

static void json_escape_name(const char *in, char *out, size_t out_sz)
{
    if (!out || out_sz == 0) {
        return;
    }
    size_t j = 0;
    if (!in) {
        out[0] = '\0';
        return;
    }
    for (size_t i = 0; in[i] != '\0' && j + 2 < out_sz; i++) {
        char c = in[i];
        if (c == '"' || c == '\\') {
            out[j++] = '\\';
            out[j++] = c;
        } else if ((unsigned char)c < 0x20) {
            /* skip */
        } else {
            out[j++] = c;
        }
    }
    out[j] = '\0';
}

/** Hub root device (sensors / scenes / security). */
static int append_hub_device_json(char *dst, size_t dst_sz, int off)
{
    return snprintf(dst + off, dst_sz > (size_t)off ? dst_sz - (size_t)off : 0,
                    "\"device\":{"
                    "\"identifiers\":[\"%s\"],"
                    "\"name\":\"SM43P Hub Panel\","
                    "\"model\":\"YC-SM43P\","
                    "\"manufacturer\":\"Withthewind\","
                    "\"sw_version\":\"ha-panel-rooms\""
                    "},"
                    "\"origin\":{\"name\":\"customer_ha_panel\"}",
                    s_dev);
}

/** Per-room device → HA Area via suggested_area (客厅/主卧/…). */
static int append_room_device_json(char *dst, size_t dst_sz, int off, int room)
{
    const char *rn = ha_room_area_name(room);
    char name_esc[40];
    char area_esc[40];
    char dname[48];
    snprintf(dname, sizeof(dname), "SM43P · %s", rn);
    json_escape_name(dname, name_esc, sizeof(name_esc));
    json_escape_name(rn, area_esc, sizeof(area_esc));
    return snprintf(dst + off, dst_sz > (size_t)off ? dst_sz - (size_t)off : 0,
                    "\"device\":{"
                    "\"identifiers\":[\"%s_room_%d\"],"
                    "\"name\":\"%s\","
                    "\"suggested_area\":\"%s\","
                    "\"via_device\":\"%s\","
                    "\"model\":\"YC-SM43P Room\","
                    "\"manufacturer\":\"Withthewind\","
                    "\"sw_version\":\"ha-panel-rooms\""
                    "},"
                    "\"origin\":{\"name\":\"customer_ha_panel\"}",
                    s_dev, room, name_esc, area_esc, s_dev);
}

static void publish_one_discovery(const char *component, const char *object_id, const char *payload)
{
    char topic[HA_TOPIC_MAX];
    snprintf(topic, sizeof(topic), "homeassistant/%s/%s/config", component, object_id);
    publish_raw(topic, payload, 1);
}

static void clear_discovery(const char *component, const char *object_id)
{
    char topic[HA_TOPIC_MAX];
    snprintf(topic, sizeof(topic), "homeassistant/%s/%s/config", component, object_id);
    publish_raw(topic, "", 1);
}

static void publish_widget_state(int room, int slot)
{
    hub_widget_t *w = hub_model_widget_by_slot(room, slot);
    char topic[112];
    char val[24];

    if (!w) {
        return;
    }

    if (w->type == HUB_W_CURTAIN || w->type == HUB_W_SHUTTER) {
        snprintf(topic, sizeof(topic), "%s/widget/%d/%d/position", s_dev, room, slot);
        snprintf(val, sizeof(val), "%d", w->level);
        publish_raw(topic, val, 1);
        snprintf(topic, sizeof(topic), "%s/widget/%d/%d/state", s_dev, room, slot);
        publish_raw(topic, (w->level > 5) ? "ON" : "OFF", 1);
        return;
    }

    if (w->type == HUB_W_CLIM || w->type == HUB_W_THERMO) {
        snprintf(topic, sizeof(topic), "%s/widget/%d/%d/mode", s_dev, room, slot);
        if (!w->on) {
            publish_raw(topic, "off", 1);
        } else {
            publish_raw(topic, (w->type == HUB_W_THERMO) ? "heat" : "cool", 1);
        }
        snprintf(topic, sizeof(topic), "%s/widget/%d/%d/temp", s_dev, room, slot);
        snprintf(val, sizeof(val), "%d", w->level);
        publish_raw(topic, val, 1);
        snprintf(topic, sizeof(topic), "%s/widget/%d/%d/cur_temp", s_dev, room, slot);
        hub_model_t *m = hub_model();
        snprintf(val, sizeof(val), "%.1f", m ? (double)m->indoor_c : 24.0);
        publish_raw(topic, val, 1);
        return;
    }

    snprintf(topic, sizeof(topic), "%s/widget/%d/%d/state", s_dev, room, slot);
    publish_raw(topic, w->on ? "ON" : "OFF", 1);

    if (w->type == HUB_W_DIMMER) {
        snprintf(topic, sizeof(topic), "%s/widget/%d/%d/brightness", s_dev, room, slot);
        snprintf(val, sizeof(val), "%d", w->on ? w->level : 0);
        publish_raw(topic, val, 1);
    }
}

static bool finish_disc(char *payload, size_t payload_sz, int n, const char *component, const char *object_id)
{
    if (n <= 0 || (size_t)n >= payload_sz - 2) {
        return false;
    }
    payload[n++] = '}';
    payload[n] = '\0';
    publish_one_discovery(component, object_id, payload);
    return true;
}

static void publish_widget_discovery(int room, int slot, const hub_widget_t *w)
{
    if (!w) {
        return;
    }

    char payload[HA_DISC_PAYLOAD_MAX];
    char name_esc[40];
    char object_id[56];
    char legacy_id[48];
    const char *label = hub_model_widget_label(w);
    const char *icon = mdi_for_wtype(w->type);

    json_escape_name(label && label[0] ? label : "控件", name_esc, sizeof(name_esc));
    snprintf(legacy_id, sizeof(legacy_id), "%s_r%d_s%d", s_dev, room, slot);
    /* Drop legacy single-device switch/number discovery that used same id. */
    clear_discovery("switch", legacy_id);
    clear_discovery("light", legacy_id);
    clear_discovery("cover", legacy_id);
    clear_discovery("number", legacy_id);
    {
        char sp[56];
        snprintf(sp, sizeof(sp), "%s_r%d_s%d_sp", s_dev, room, slot);
        clear_discovery("number", sp);
    }

    int n = 0;

    if (w->type == HUB_W_DIMMER || w->type == HUB_W_ONOFF) {
        snprintf(object_id, sizeof(object_id), "%s_r%d_s%d_light", s_dev, room, slot);
        if (w->type == HUB_W_DIMMER) {
            n = snprintf(payload, sizeof(payload),
                         "{"
                         "\"name\":\"%s\","
                         "\"unique_id\":\"%s\","
                         "\"icon\":\"%s\","
                         "\"command_topic\":\"%s/widget/%d/%d/set\","
                         "\"state_topic\":\"%s/widget/%d/%d/state\","
                         "\"brightness_command_topic\":\"%s/widget/%d/%d/brightness/set\","
                         "\"brightness_state_topic\":\"%s/widget/%d/%d/brightness\","
                         "\"brightness_scale\":100,"
                         "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
                         "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                         name_esc, object_id, icon, s_dev, room, slot, s_dev, room, slot, s_dev, room, slot,
                         s_dev, room, slot, s_dev);
        } else {
            n = snprintf(payload, sizeof(payload),
                         "{"
                         "\"name\":\"%s\","
                         "\"unique_id\":\"%s\","
                         "\"icon\":\"%s\","
                         "\"command_topic\":\"%s/widget/%d/%d/set\","
                         "\"state_topic\":\"%s/widget/%d/%d/state\","
                         "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
                         "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                         name_esc, object_id, icon, s_dev, room, slot, s_dev, room, slot, s_dev);
        }
        n += append_room_device_json(payload, sizeof(payload), n, room);
        finish_disc(payload, sizeof(payload), n, "light", object_id);
        return;
    }

    if (w->type == HUB_W_CURTAIN || w->type == HUB_W_SHUTTER) {
        snprintf(object_id, sizeof(object_id), "%s_r%d_s%d_cover", s_dev, room, slot);
        n = snprintf(payload, sizeof(payload),
                     "{"
                     "\"name\":\"%s\","
                     "\"unique_id\":\"%s\","
                     "\"icon\":\"%s\","
                     "\"command_topic\":\"%s/widget/%d/%d/set\","
                     "\"state_topic\":\"%s/widget/%d/%d/state\","
                     "\"position_topic\":\"%s/widget/%d/%d/position\","
                     "\"set_position_topic\":\"%s/widget/%d/%d/position/set\","
                     "\"payload_open\":\"ON\",\"payload_close\":\"OFF\",\"payload_stop\":\"STOP\","
                     "\"state_open\":\"ON\",\"state_closed\":\"OFF\","
                     "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                     name_esc, object_id, icon, s_dev, room, slot, s_dev, room, slot, s_dev, room, slot,
                     s_dev, room, slot, s_dev);
        n += append_room_device_json(payload, sizeof(payload), n, room);
        finish_disc(payload, sizeof(payload), n, "cover", object_id);
        return;
    }

    if (w->type == HUB_W_CLIM || w->type == HUB_W_THERMO) {
        const char *modes = (w->type == HUB_W_THERMO) ? "[\"off\",\"heat\"]" : "[\"off\",\"cool\"]";
        snprintf(object_id, sizeof(object_id), "%s_r%d_s%d_climate", s_dev, room, slot);
        n = snprintf(payload, sizeof(payload),
                     "{"
                     "\"name\":\"%s\","
                     "\"unique_id\":\"%s\","
                     "\"icon\":\"%s\","
                     "\"modes\":%s,"
                     "\"mode_command_topic\":\"%s/widget/%d/%d/mode/set\","
                     "\"mode_state_topic\":\"%s/widget/%d/%d/mode\","
                     "\"temperature_command_topic\":\"%s/widget/%d/%d/temp/set\","
                     "\"temperature_state_topic\":\"%s/widget/%d/%d/temp\","
                     "\"current_temperature_topic\":\"%s/widget/%d/%d/cur_temp\","
                     "\"min_temp\":16,\"max_temp\":30,\"temp_step\":1,"
                     "\"temperature_unit\":\"C\","
                     "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                     name_esc, object_id, icon, modes, s_dev, room, slot, s_dev, room, slot, s_dev, room, slot,
                     s_dev, room, slot, s_dev, room, slot, s_dev);
        n += append_room_device_json(payload, sizeof(payload), n, room);
        finish_disc(payload, sizeof(payload), n, "climate", object_id);
        return;
    }

    if (w->type == HUB_W_FAN) {
        snprintf(object_id, sizeof(object_id), "%s_r%d_s%d_fan", s_dev, room, slot);
        n = snprintf(payload, sizeof(payload),
                     "{"
                     "\"name\":\"%s\","
                     "\"unique_id\":\"%s\","
                     "\"icon\":\"%s\","
                     "\"command_topic\":\"%s/widget/%d/%d/set\","
                     "\"state_topic\":\"%s/widget/%d/%d/state\","
                     "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
                     "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                     name_esc, object_id, icon, s_dev, room, slot, s_dev, room, slot, s_dev);
        n += append_room_device_json(payload, sizeof(payload), n, room);
        finish_disc(payload, sizeof(payload), n, "fan", object_id);
        return;
    }

    /* plug / default → switch */
    snprintf(object_id, sizeof(object_id), "%s_r%d_s%d_sw", s_dev, room, slot);
    n = snprintf(payload, sizeof(payload),
                 "{"
                 "\"name\":\"%s\","
                 "\"unique_id\":\"%s\","
                 "\"icon\":\"%s\","
                 "\"command_topic\":\"%s/widget/%d/%d/set\","
                 "\"state_topic\":\"%s/widget/%d/%d/state\","
                 "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
                 "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                 name_esc, object_id, icon, s_dev, room, slot, s_dev, room, slot, s_dev);
    n += append_room_device_json(payload, sizeof(payload), n, room);
    finish_disc(payload, sizeof(payload), n, "switch", object_id);
}

static void publish_hub_sensor(const char *object_suffix, const char *name, const char *icon,
                               const char *state_topic_suffix, const char *unit, const char *device_class,
                               const char *state_class)
{
    char payload[HA_DISC_PAYLOAD_MAX];
    char object_id[56];
    char name_esc[40];
    char extra[192] = {0};
    json_escape_name(name, name_esc, sizeof(name_esc));
    snprintf(object_id, sizeof(object_id), "%s_%s", s_dev, object_suffix);
    if (unit) {
        snprintf(extra + strlen(extra), sizeof(extra) - strlen(extra),
                 "\"unit_of_measurement\":\"%s\",", unit);
    }
    if (device_class) {
        snprintf(extra + strlen(extra), sizeof(extra) - strlen(extra), "\"device_class\":\"%s\",",
                 device_class);
    }
    if (state_class) {
        snprintf(extra + strlen(extra), sizeof(extra) - strlen(extra), "\"state_class\":\"%s\",",
                 state_class);
    }

    int n = snprintf(payload, sizeof(payload),
                     "{"
                     "\"name\":\"%s\","
                     "\"unique_id\":\"%s\","
                     "\"icon\":\"%s\","
                     "\"state_topic\":\"%s/%s\","
                     "%s"
                     "\"availability_topic\":\"%s/status\",",
                     name_esc, object_id, icon, s_dev, state_topic_suffix, extra, s_dev);
    n += append_hub_device_json(payload, sizeof(payload), n);
    finish_disc(payload, sizeof(payload), n, "sensor", object_id);
}

static void publish_scene_button(const char *scene_id, const char *label)
{
    char payload[HA_DISC_PAYLOAD_MAX];
    char object_id[56];
    char name_esc[40];
    json_escape_name(label, name_esc, sizeof(name_esc));
    snprintf(object_id, sizeof(object_id), "%s_btn_%s", s_dev, scene_id);
    int n = snprintf(payload, sizeof(payload),
                     "{"
                     "\"name\":\"%s\","
                     "\"unique_id\":\"%s\","
                     "\"icon\":\"mdi:palette\","
                     "\"command_topic\":\"%s/display/scene/set\","
                     "\"payload_press\":\"%s\","
                     "\"availability_topic\":\"%s/status\",",
                     name_esc, object_id, s_dev, scene_id, s_dev);
    n += append_hub_device_json(payload, sizeof(payload), n);
    finish_disc(payload, sizeof(payload), n, "button", object_id);
}

static void publish_discovery(void)
{
    char payload[HA_DISC_PAYLOAD_MAX];
    char object_id[56];
    char name_esc[40];
    int n;

    hub_model_t *m = hub_model();
    if (m) {
        for (int room = 0; room < HUB_ROOM_COUNT; room++) {
            int count = m->widget_count[room];
            if (count > HUB_WIDGET_MAX) {
                count = HUB_WIDGET_MAX;
            }
            for (int slot = 0; slot < count; slot++) {
                publish_widget_discovery(room, slot, &m->widgets[room][slot]);
            }
        }
    }

    publish_hub_sensor("temp", "室内温度", "mdi:thermometer", "sensor/temp/state", "°C", "temperature",
                       "measurement");
    publish_hub_sensor("rh", "室内湿度", "mdi:water-percent", "sensor/rh/state", "%", "humidity", "measurement");
    publish_hub_sensor("power", "功率", "mdi:flash", "sensor/power/state", "kW", "power", "measurement");
    publish_hub_sensor("online_pts", "在线点数", "mdi:lan-connect", "sensor/online_pts/state", NULL, NULL,
                       "measurement");
    publish_hub_sensor("scene_state", "当前情景", "mdi:palette", "sensor/scene/state", NULL, NULL, NULL);
    publish_hub_sensor("room_state", "当前房间", "mdi:floor-plan", "sensor/room/state", NULL, NULL, NULL);

    /* Armed */
    snprintf(object_id, sizeof(object_id), "%s_armed", s_dev);
    n = snprintf(payload, sizeof(payload),
                 "{"
                 "\"name\":\"布防\","
                 "\"unique_id\":\"%s\","
                 "\"icon\":\"mdi:shield-home\","
                 "\"command_topic\":\"%s/security/armed/set\","
                 "\"state_topic\":\"%s/security/armed/state\","
                 "\"payload_on\":\"ON\",\"payload_off\":\"OFF\","
                 "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                 object_id, s_dev, s_dev, s_dev);
    n += append_hub_device_json(payload, sizeof(payload), n);
    finish_disc(payload, sizeof(payload), n, "switch", object_id);

    /* Toast */
    snprintf(object_id, sizeof(object_id), "%s_toast", s_dev);
    n = snprintf(payload, sizeof(payload),
                 "{"
                 "\"name\":\"屏上提示\","
                 "\"unique_id\":\"%s\","
                 "\"icon\":\"mdi:message-text\","
                 "\"command_topic\":\"%s/display/toast/set\","
                 "\"availability_topic\":\"%s/status\",\"mode\":\"text\",",
                 object_id, s_dev, s_dev);
    n += append_hub_device_json(payload, sizeof(payload), n);
    finish_disc(payload, sizeof(payload), n, "text", object_id);

    /* Scene select — full id list */
    snprintf(object_id, sizeof(object_id), "%s_scene", s_dev);
    n = snprintf(payload, sizeof(payload),
                 "{"
                 "\"name\":\"情景模式\","
                 "\"unique_id\":\"%s\","
                 "\"icon\":\"mdi:home-switch\","
                 "\"command_topic\":\"%s/display/scene/set\","
                 "\"state_topic\":\"%s/sensor/scene/state\","
                 "\"options\":[\"home\",\"away\",\"sleep\",\"movie\",\"guest\",\"eco\",\"morning\",\"alloff\"],"
                 "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                 object_id, s_dev, s_dev, s_dev);
    n += append_hub_device_json(payload, sizeof(payload), n);
    finish_disc(payload, sizeof(payload), n, "select", object_id);

    publish_scene_button("home", "情景·回家");
    publish_scene_button("away", "情景·离家");
    publish_scene_button("sleep", "情景·睡眠");
    publish_scene_button("movie", "情景·观影");
    publish_scene_button("guest", "情景·会客");
    publish_scene_button("eco", "情景·节能");
    publish_scene_button("morning", "情景·晨起");
    publish_scene_button("alloff", "情景·全关");

    /* Room select — drives panel UI room */
    snprintf(object_id, sizeof(object_id), "%s_room", s_dev);
    json_escape_name("面板房间", name_esc, sizeof(name_esc));
    n = snprintf(payload, sizeof(payload),
                 "{"
                 "\"name\":\"%s\","
                 "\"unique_id\":\"%s\","
                 "\"icon\":\"mdi:home-floor-0\","
                 "\"command_topic\":\"%s/display/room/set\","
                 "\"state_topic\":\"%s/sensor/room/state\","
                 "\"options\":[\"客厅\",\"主卧\",\"厨房\",\"书房\"],"
                 "\"availability_topic\":\"%s/status\",\"optimistic\":false,",
                 name_esc, object_id, s_dev, s_dev, s_dev);
    n += append_hub_device_json(payload, sizeof(payload), n);
    finish_disc(payload, sizeof(payload), n, "select", object_id);

    ESP_LOGI(TAG, "discovery published hub=%s rooms=%d (area-mapped)", s_dev, HUB_ROOM_COUNT);
}

static void publish_snapshot(void)
{
    hub_model_t *m = hub_model();
    if (!m) {
        return;
    }

    for (int room = 0; room < HUB_ROOM_COUNT; room++) {
        int count = m->widget_count[room];
        if (count > HUB_WIDGET_MAX) {
            count = HUB_WIDGET_MAX;
        }
        for (int slot = 0; slot < count; slot++) {
            publish_widget_state(room, slot);
        }
    }

    char topic[96];
    char val[48];

    snprintf(topic, sizeof(topic), "%s/sensor/temp/state", s_dev);
    snprintf(val, sizeof(val), "%.1f", (double)m->indoor_c);
    publish_raw(topic, val, 1);

    snprintf(topic, sizeof(topic), "%s/sensor/rh/state", s_dev);
    snprintf(val, sizeof(val), "%d", m->rh);
    publish_raw(topic, val, 1);

    snprintf(topic, sizeof(topic), "%s/sensor/power/state", s_dev);
    snprintf(val, sizeof(val), "%.2f", (double)m->power_kw);
    publish_raw(topic, val, 1);

    snprintf(topic, sizeof(topic), "%s/sensor/online_pts/state", s_dev);
    snprintf(val, sizeof(val), "%d", m->online_pts);
    publish_raw(topic, val, 1);

    snprintf(topic, sizeof(topic), "%s/sensor/scene/state", s_dev);
    publish_raw(topic, m->active_scene[0] ? m->active_scene : "home", 1);

    snprintf(topic, sizeof(topic), "%s/sensor/room/state", s_dev);
    publish_raw(topic, ha_room_area_name(m->room_idx), 1);

    snprintf(topic, sizeof(topic), "%s/security/armed/state", s_dev);
    publish_raw(topic, m->armed ? "ON" : "OFF", 1);
}

static int room_index_from_name(const char *name)
{
    if (!name) {
        return -1;
    }
    for (int i = 0; i < HUB_ROOM_COUNT; i++) {
        if (strcmp(name, ha_room_area_name(i)) == 0) {
            return i;
        }
    }
    if (strcmp(name, "Living") == 0 || strcmp(name, "0") == 0) {
        return 0;
    }
    if (strcmp(name, "Bedroom") == 0 || strcmp(name, "1") == 0) {
        return 1;
    }
    if (strcmp(name, "Kitchen") == 0 || strcmp(name, "2") == 0) {
        return 2;
    }
    if (strcmp(name, "Study") == 0 || strcmp(name, "3") == 0) {
        return 3;
    }
    return -1;
}

static void apply_cmd_lvgl(void *arg)
{
    ha_cmd_t *cmd = (ha_cmd_t *)arg;
    if (!cmd) {
        return;
    }

    if (cmd->has_toast) {
        hub_model_toast(cmd->toast);
        hub_ui_refresh();
        ESP_LOGI(TAG, "toast='%s'", cmd->toast);
    }
    if (cmd->has_scene) {
        hub_model_apply_scene(cmd->scene);
        hub_ui_refresh();
        wifi_ha_mqtt_client_schedule_sync();
        ESP_LOGI(TAG, "scene='%s'", cmd->scene);
    }
    if (cmd->has_room_sel) {
        hub_model_set_room(cmd->room_sel);
        hub_ui_go(HUB_ROUTE_ROOM);
        hub_ui_refresh();
        {
            char topic[96];
            snprintf(topic, sizeof(topic), "%s/sensor/room/state", s_dev);
            publish_raw(topic, ha_room_area_name(cmd->room_sel), 1);
        }
        ESP_LOGI(TAG, "room=%d (%s)", cmd->room_sel, ha_room_area_name(cmd->room_sel));
    }
    if (cmd->has_route) {
        hub_ui_go(cmd->route);
        ESP_LOGI(TAG, "route=%d", cmd->route);
    }
    if (cmd->has_armed) {
        hub_model_set_armed(cmd->armed);
        hub_ui_refresh();
        char topic[96];
        snprintf(topic, sizeof(topic), "%s/security/armed/state", s_dev);
        publish_raw(topic, cmd->armed ? "ON" : "OFF", 1);
        ESP_LOGI(TAG, "armed=%d", (int)cmd->armed);
    }
    if (cmd->has_climate_mode) {
        hub_widget_t *w = hub_model_widget_by_slot(cmd->room, cmd->slot);
        if (w && (w->type == HUB_W_CLIM || w->type == HUB_W_THERMO)) {
            if (strcmp(cmd->climate_mode, "off") == 0) {
                w->on = false;
            } else {
                w->on = true;
            }
            hub_model_sync_legacy();
            (void)app_bus_bridge_notify_widget(cmd->room, cmd->slot);
            hub_ui_refresh();
            publish_widget_state(cmd->room, cmd->slot);
            ESP_LOGI(TAG, "climate r%d s%d mode=%s", cmd->room, cmd->slot, cmd->climate_mode);
        }
    }
    if (cmd->has_level) {
        hub_model_set_widget_level(cmd->room, cmd->slot, cmd->level);
        hub_widget_t *w = hub_model_widget_by_slot(cmd->room, cmd->slot);
        if (w && (w->type == HUB_W_CURTAIN || w->type == HUB_W_SHUTTER)) {
            w->on = (cmd->level > 5);
            hub_model_sync_legacy();
        }
        (void)app_bus_bridge_notify_widget(cmd->room, cmd->slot);
        hub_ui_refresh();
        publish_widget_state(cmd->room, cmd->slot);
        ESP_LOGI(TAG, "level r%d s%d -> %d", cmd->room, cmd->slot, cmd->level);
    }
    if (cmd->has_on) {
        hub_widget_t *w = hub_model_widget_by_slot(cmd->room, cmd->slot);
        if (w) {
            w->on = cmd->on;
            if (w->type == HUB_W_DIMMER && cmd->on && w->level <= 0) {
                w->level = 55;
            }
            if (w->type == HUB_W_CURTAIN || w->type == HUB_W_SHUTTER) {
                if (cmd->on && w->level < 50) {
                    w->level = 100;
                } else if (!cmd->on) {
                    w->level = 0;
                }
            }
            hub_model_sync_legacy();
        }
        (void)app_bus_bridge_notify_widget(cmd->room, cmd->slot);
        hub_ui_refresh();
        publish_widget_state(cmd->room, cmd->slot);
        ESP_LOGI(TAG, "widget r%d s%d -> %s", cmd->room, cmd->slot, cmd->on ? "ON" : "OFF");
    }

    free(cmd);
}

static void handle_mqtt_data(const char *topic, const char *payload)
{
    if (!topic || !payload) {
        return;
    }
    ESP_LOGI(TAG, "rx topic=%s payload=%s", topic, payload);

    ha_cmd_t *cmd = calloc(1, sizeof(*cmd));
    if (!cmd) {
        return;
    }

    if (strcmp(topic, s_topic_toast) == 0) {
        snprintf(cmd->toast, sizeof(cmd->toast), "%s", payload);
        cmd->has_toast = true;
    } else if (strcmp(topic, s_topic_scene) == 0) {
        snprintf(cmd->scene, sizeof(cmd->scene), "%s", payload);
        cmd->has_scene = true;
    } else if (strcmp(topic, s_topic_armed) == 0) {
        cmd->has_armed = true;
        cmd->armed = payload_is_on(payload);
    } else if (strcmp(topic, s_topic_room) == 0) {
        int idx = room_index_from_name(payload);
        if (idx < 0) {
            free(cmd);
            return;
        }
        cmd->has_room_sel = true;
        cmd->room_sel = idx;
    } else if (strstr(topic, "/display/route/set") != NULL) {
        cmd->route = atoi(payload);
        cmd->has_route = true;
    } else {
        const char *wp = strstr(topic, "/widget/");
        if (!wp) {
            free(cmd);
            return;
        }
        wp += 8;
        int room = 0, slot = 0;
        char tail[40] = {0};
        if (sscanf(wp, "%d/%d/%39s", &room, &slot, tail) != 3) {
            free(cmd);
            return;
        }
        cmd->room = room;
        cmd->slot = slot;
        if (strcmp(tail, "set") == 0) {
            cmd->has_on = true;
            cmd->on = payload_is_on(payload);
        } else if (strcmp(tail, "brightness/set") == 0 || strcmp(tail, "position/set") == 0 ||
                   strcmp(tail, "level/set") == 0 || strcmp(tail, "temp/set") == 0) {
            cmd->has_level = true;
            cmd->level = atoi(payload);
            if (strcmp(tail, "temp/set") == 0 || strcmp(tail, "level/set") == 0) {
                if (cmd->level < 16) {
                    cmd->level = 16;
                }
                if (cmd->level > 30) {
                    cmd->level = 30;
                }
            } else {
                if (cmd->level < 0) {
                    cmd->level = 0;
                }
                if (cmd->level > 100) {
                    cmd->level = 100;
                }
                cmd->has_on = true;
                cmd->on = (cmd->level > 0);
            }
        } else if (strcmp(tail, "mode/set") == 0) {
            cmd->has_climate_mode = true;
            snprintf(cmd->climate_mode, sizeof(cmd->climate_mode), "%s", payload);
        } else {
            free(cmd);
            return;
        }
    }

    if (!gui_task_post_lvgl(apply_cmd_lvgl, cmd)) {
        free(cmd);
    }
}

static void sync_timer_cb(void *arg)
{
    (void)arg;
    publish_snapshot();
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t event = event_data;
    if (!event) {
        return;
    }

    switch ((esp_mqtt_event_id_t)event_id) {
    case MQTT_EVENT_CONNECTED:
        ESP_LOGI(TAG, "connected to HA broker");
        publish_availability(true);
        publish_discovery();
        esp_mqtt_client_subscribe(s_mqtt, s_topic_cmd, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_toast, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_scene, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_armed, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_bri, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_pos, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_level, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_mode, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_temp, 1);
        esp_mqtt_client_subscribe(s_mqtt, s_topic_room, 1);
        {
            char route_t[96];
            snprintf(route_t, sizeof(route_t), "%s/display/route/set", s_dev);
            esp_mqtt_client_subscribe(s_mqtt, route_t, 1);
        }
        if (!s_sync_timer) {
            const esp_timer_create_args_t targs = {
                .callback = &sync_timer_cb,
                .name = "ha_sync",
            };
            (void)esp_timer_create(&targs, &s_sync_timer);
        }
        if (s_sync_timer) {
            (void)esp_timer_stop(s_sync_timer);
            (void)esp_timer_start_periodic(s_sync_timer, HA_SYNC_PERIOD_US);
        }
        publish_snapshot();
        break;
    case MQTT_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "disconnected uri=%s (need same subnet as broker; WiFi panel is usually 192.168.35.x)",
                 CONFIG_APP_HA_MQTT_URI);
        if (s_sync_timer) {
            (void)esp_timer_stop(s_sync_timer);
        }
        break;
    case MQTT_EVENT_ERROR:
        ESP_LOGE(TAG, "mqtt error uri=%s — TCP/TLS to broker failed (timeout=unreachable or auth later)",
                 CONFIG_APP_HA_MQTT_URI);
        break;
    case MQTT_EVENT_DATA: {
        if (event->topic_len <= 0 || event->data_len <= 0) {
            break;
        }
        if (event->current_data_offset != 0 || event->total_data_len != event->data_len) {
            break;
        }
        char topic[160] = {0};
        char payload[256] = {0};
        int tlen = event->topic_len < (int)sizeof(topic) - 1 ? event->topic_len : (int)sizeof(topic) - 1;
        int dlen = event->data_len < (int)sizeof(payload) - 1 ? event->data_len : (int)sizeof(payload) - 1;
        memcpy(topic, event->topic, (size_t)tlen);
        memcpy(payload, event->data, (size_t)dlen);
        handle_mqtt_data(topic, payload);
        break;
    }
    default:
        break;
    }
}

void wifi_ha_mqtt_client_stop(void)
{
    if (!s_started) {
        return;
    }
    s_started = false;
    if (s_sync_timer) {
        (void)esp_timer_stop(s_sync_timer);
    }
    if (s_mqtt) {
        publish_availability(false);
        (void)esp_mqtt_client_stop(s_mqtt);
        esp_mqtt_client_destroy(s_mqtt);
        s_mqtt = NULL;
    }
    ESP_LOGI(TAG, "stopped");
}

bool wifi_ha_mqtt_client_is_started(void)
{
    return s_started;
}

bool wifi_ha_mqtt_client_user_enabled(void)
{
    ha_mqtt_load_user_pref();
    return s_user_enabled;
}

void wifi_ha_mqtt_client_set_user_enabled(bool enable)
{
    ha_mqtt_load_user_pref();
    s_user_enabled = enable;
    ha_mqtt_save_user_pref();
    if (!enable) {
        wifi_ha_mqtt_client_stop();
        return;
    }
    if (wifi_management_is_connected()) {
        (void)wifi_ha_mqtt_client_start();
    }
}

void wifi_ha_mqtt_client_schedule_sync(void)
{
    if (!s_started || !s_mqtt) {
        return;
    }
    publish_snapshot();
}

esp_err_t wifi_ha_mqtt_client_start(void)
{
    ha_mqtt_load_user_pref();
    if (!s_user_enabled) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_started) {
        return ESP_OK;
    }

    snprintf(s_dev, sizeof(s_dev), "%s", CONFIG_APP_HA_MQTT_DEVICE_ID);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "%s/widget/+/+/set", s_dev);
    snprintf(s_topic_toast, sizeof(s_topic_toast), "%s/display/toast/set", s_dev);
    snprintf(s_topic_scene, sizeof(s_topic_scene), "%s/display/scene/set", s_dev);
    snprintf(s_topic_avail, sizeof(s_topic_avail), "%s/status", s_dev);
    snprintf(s_topic_armed, sizeof(s_topic_armed), "%s/security/armed/set", s_dev);
    snprintf(s_topic_bri, sizeof(s_topic_bri), "%s/widget/+/+/brightness/set", s_dev);
    snprintf(s_topic_pos, sizeof(s_topic_pos), "%s/widget/+/+/position/set", s_dev);
    snprintf(s_topic_level, sizeof(s_topic_level), "%s/widget/+/+/level/set", s_dev);
    snprintf(s_topic_mode, sizeof(s_topic_mode), "%s/widget/+/+/mode/set", s_dev);
    snprintf(s_topic_temp, sizeof(s_topic_temp), "%s/widget/+/+/temp/set", s_dev);
    snprintf(s_topic_room, sizeof(s_topic_room), "%s/display/room/set", s_dev);

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = CONFIG_APP_HA_MQTT_URI,
        .credentials.client_id = CONFIG_APP_HA_MQTT_DEVICE_ID,
        .session.keepalive = HA_KEEPALIVE_SEC,
        .session.last_will =
            {
                .topic = s_topic_avail,
                .msg = "offline",
                .msg_len = 7,
                .qos = 1,
                .retain = true,
            },
        .network.disable_auto_reconnect = false,
        .network.timeout_ms = 10000,
        .network.reconnect_timeout_ms = 20000,
        .network.refresh_connection_after_ms = 0,
    };
    if (CONFIG_APP_HA_MQTT_USER[0] != '\0') {
        cfg.credentials.username = CONFIG_APP_HA_MQTT_USER;
        cfg.credentials.authentication.password = CONFIG_APP_HA_MQTT_PASSWORD;
    }

    s_mqtt = esp_mqtt_client_init(&cfg);
    if (!s_mqtt) {
        return ESP_FAIL;
    }
    esp_err_t err = esp_mqtt_client_register_event(s_mqtt, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    if (err != ESP_OK) {
        return err;
    }
    err = esp_mqtt_client_start(s_mqtt);
    if (err != ESP_OK) {
        return err;
    }
    s_started = true;
    ESP_LOGI(TAG, "started uri=%s device=%s (room/area discovery)", CONFIG_APP_HA_MQTT_URI, s_dev);
    return ESP_OK;
}

#endif /* CONFIG_APP_FEATURE_HA_MQTT */
