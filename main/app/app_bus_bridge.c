/**
 * @file app_bus_bridge.c
 * @brief Zigbee bridge with per-widget map + status poll → hub_model.
 */
#include "app_bus_bridge.h"

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

#include "esp_log.h"
#include "esp_err.h"

#include "app_beep.h"
#include "app_zigbee_auto.h"
#include "app_zigbee_gw.h"
#include "app_zigbee_map.h"
#include "app_zigbee_scene.h"
#include "gui_task.h"
#include "hub_climate_offset.h"
#include "hub_model.h"
#include "hub_ui.h"

#include "sdkconfig.h"

static const char *TAG = "bus_bridge";

typedef enum {
    BUS_CMD_WRITE = 1,
    BUS_CMD_POLL_ONE,
    BUS_CMD_POLL_ALL,
    BUS_CMD_PERMIT_JOIN,
    BUS_CMD_DISCOVER,
    BUS_CMD_OPEN_UART,
    BUS_CMD_QUERY_EPS,
    BUS_CMD_QUERY_MAC,
    BUS_CMD_QUERY_SIMPLE,
    BUS_CMD_CTRL,
    BUS_CMD_COLOR_HS,
    BUS_CMD_COLOR_TEMP,
    BUS_CMD_IDENTIFY,
} bus_cmd_t;

typedef enum {
    BUS_CTRL_OFF = 0,
    BUS_CTRL_ON = 1,
    BUS_CTRL_TOGGLE = 2,
} bus_ctrl_mode_t;

typedef struct {
    bus_cmd_t cmd;
    uint16_t short_addr;
    uint8_t ep;
    uint16_t value;
    int8_t room;
    int8_t slot;
    uint8_t join_sec;
    bool level; /**< write: true=LEVEL, false=ONOFF */
    uint8_t hue; /**< ZCL 0..254 for COLOR_HS */
    uint8_t sat;
} bus_job_t;

static QueueHandle_t s_q;
static TaskHandle_t s_task;
static bool s_poll_en = true;
static uint32_t s_poll_ms = 8000; /* quieter air: was 5s, still overlaps dead-node timeouts */
static TickType_t s_air_quiet_until; /* skip status poll while TX is hot */

#define BUS_Q_DEPTH 32
#define BUS_TX_GAP_MS 100          /* base gap between air jobs */
#define BUS_AIR_QUIET_MS 2500      /* skip polls after each TX */
#define BUS_SCENE_HOLD_MS 6000     /* scene_run default air hold */
#define BUS_POLL_FAIL_SKIP_MS 60000
#define BUS_POLL_FAIL_LIMIT 3
#define BUS_POLL_BAD_MAX 24

typedef struct {
    uint16_t nwk;
    uint8_t fails;
    TickType_t skip_until;
} bus_poll_bad_t;

static bus_poll_bad_t s_poll_bad[BUS_POLL_BAD_MAX];

static bus_poll_bad_t *poll_bad_slot(uint16_t nwk, bool create)
{
    if (nwk == 0) {
        return NULL;
    }
    bus_poll_bad_t *free_slot = NULL;
    for (int i = 0; i < BUS_POLL_BAD_MAX; i++) {
        if (s_poll_bad[i].nwk == nwk) {
            return &s_poll_bad[i];
        }
        if (create && free_slot == NULL && s_poll_bad[i].nwk == 0) {
            free_slot = &s_poll_bad[i];
        }
    }
    if (create && free_slot) {
        free_slot->nwk = nwk;
        free_slot->fails = 0;
        free_slot->skip_until = 0;
        return free_slot;
    }
    return NULL;
}

static bool poll_should_skip(uint16_t nwk)
{
    bus_poll_bad_t *b = poll_bad_slot(nwk, false);
    if (!b) {
        return false;
    }
    return b->skip_until != 0 && xTaskGetTickCount() < b->skip_until;
}

static void poll_note_result(uint16_t nwk, bool ok)
{
    bus_poll_bad_t *b = poll_bad_slot(nwk, !ok);
    if (!b) {
        return;
    }
    if (ok) {
        b->fails = 0;
        b->skip_until = 0;
        return;
    }
    if (b->fails < 255) {
        b->fails++;
    }
    if (b->fails >= BUS_POLL_FAIL_LIMIT) {
        b->skip_until = xTaskGetTickCount() + pdMS_TO_TICKS(BUS_POLL_FAIL_SKIP_MS);
        ESP_LOGW(TAG, "poll backoff 0x%04X for %ds (fails=%u)", nwk, BUS_POLL_FAIL_SKIP_MS / 1000,
                 (unsigned)b->fails);
        b->fails = 0;
    }
}

static bool bus_cmd_is_air_tx(bus_cmd_t cmd)
{
    return cmd == BUS_CMD_WRITE || cmd == BUS_CMD_CTRL || cmd == BUS_CMD_COLOR_HS ||
           cmd == BUS_CMD_COLOR_TEMP || cmd == BUS_CMD_IDENTIFY;
}

/** Fold newer same-key air jobs into *job; put unrelated jobs back on the queue. */
static void absorb_newer_air_jobs(bus_job_t *job)
{
    if (!s_q || !job || !bus_cmd_is_air_tx(job->cmd)) {
        return;
    }
    bus_job_t held[BUS_Q_DEPTH];
    size_t hn = 0;
    bus_job_t t;
    while (xQueueReceive(s_q, &t, 0) == pdTRUE) {
        if (bus_cmd_is_air_tx(t.cmd) && t.cmd == job->cmd && t.short_addr == job->short_addr &&
            t.ep == job->ep) {
            *job = t; /* latest wins */
            continue;
        }
        /* Drop pending ColorHS after an Off/zero-level write to the same node. */
        if (job->cmd == BUS_CMD_WRITE && t.cmd == BUS_CMD_COLOR_HS &&
            t.short_addr == job->short_addr && t.ep == job->ep &&
            ((job->level && job->value == 0) || (!job->level && job->value == 0))) {
            continue;
        }
        /* Drop identify while a control burst is in flight — it blocks the worker. */
        if (t.cmd == BUS_CMD_IDENTIFY &&
            (job->cmd == BUS_CMD_WRITE || job->cmd == BUS_CMD_CTRL || job->cmd == BUS_CMD_COLOR_HS ||
             job->cmd == BUS_CMD_COLOR_TEMP)) {
            ESP_LOGW(TAG, "drop identify 0x%04X — control burst owns air", t.short_addr);
            continue;
        }
        if (hn < BUS_Q_DEPTH) {
            held[hn++] = t;
        }
    }
    for (size_t i = 0; i < hn; i++) {
        (void)xQueueSend(s_q, &held[i], 0);
    }
}

static void mark_air_busy_ms(uint32_t ms)
{
    if (ms < BUS_AIR_QUIET_MS) {
        ms = BUS_AIR_QUIET_MS;
    }
    TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(ms);
    if (until > s_air_quiet_until) {
        s_air_quiet_until = until;
    }
}

static void mark_air_busy(void)
{
    mark_air_busy_ms(BUS_AIR_QUIET_MS);
}

void app_bus_bridge_hold_air(uint32_t ms)
{
    if (ms == 0) {
        ms = BUS_SCENE_HOLD_MS;
    }
    mark_air_busy_ms(ms);
}

static bool air_is_busy(void)
{
    if (s_q && uxQueueMessagesWaiting(s_q) > 0) {
        return true;
    }
    return s_air_quiet_until != 0 && xTaskGetTickCount() < s_air_quiet_until;
}

/** Stretch TX gap when the queue is deep (scene multi-device fan-out). */
static uint32_t tx_gap_ms(void)
{
    UBaseType_t n = s_q ? uxQueueMessagesWaiting(s_q) : 0;
    if (n >= 8) {
        return 160;
    }
    if (n >= 4) {
        return 130;
    }
    return BUS_TX_GAP_MS;
}

static bool queue_send_job(const bus_job_t *job)
{
    if (!s_q || !job) {
        return false;
    }
    if (xQueueSend(s_q, job, 0) == pdTRUE) {
        return true;
    }
    /* Queue full: drop one stale air job then retry (prefer keeping control traffic). */
    bus_job_t dump;
    if (xQueueReceive(s_q, &dump, 0) == pdTRUE) {
        ESP_LOGW(TAG, "queue full — drop cmd=%d dest=0x%04X", (int)dump.cmd, dump.short_addr);
    }
    return xQueueSend(s_q, job, 0) == pdTRUE;
}

static void refresh_cb(void *arg)
{
    (void)arg;
    hub_ui_notify_soft();
}

static void apply_and_refresh(const app_zigbee_binding_t *b, uint16_t val)
{
    if (app_zigbee_map_apply_val(b, val)) {
        (void)gui_task_post_lvgl(refresh_cb, NULL);
    }
}

static void on_zb_report(uint16_t short_addr, uint8_t ep, app_zb_report_kind_t kind, int32_t value,
                         void *user)
{
    (void)user;
    const app_zigbee_binding_t *b = app_zigbee_map_find_by_addr(short_addr, ep);
    if (!b) {
        ESP_LOGD(TAG, "report unbound 0x%04X ep=%u kind=%d", short_addr, ep, (int)kind);
        return;
    }
    hub_widget_t *w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
    if (!w || !w->enabled) {
        return;
    }

    if (kind == APP_ZB_REP_TEMP_C && w->type == HUB_W_ENV) {
        int t = (int)value;
        if (t < -40) {
            t = -40;
        }
        if (t > 80) {
            t = 80;
        }
        if (w->level != t || !w->on) {
            hub_model_set_widget_level((int)b->room, (int)b->slot, t);
            w = hub_model_widget_by_slot((int)b->room, (int)b->slot);
            if (w && !w->on) {
                hub_model_toggle_widget((int)b->room, (int)b->slot);
            }
            hub_model_sync_legacy();
        }
        /* Feed home-page climate (works without onboard AHT20). */
        hub_climate_note_zigbee_temp_c(t);
        app_zigbee_scene_on_climate(t, hub_climate_raw_rh());
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }
    if (kind == APP_ZB_REP_RH && w->type == HUB_W_ENV) {
        int rh = (int)value;
        if (rh < 0) {
            rh = 0;
        }
        if (rh > 100) {
            rh = 100;
        }
        if (w->hue != rh) {
            hub_model_set_widget_color((int)b->room, (int)b->slot, rh, w->sat);
        }
        hub_climate_note_zigbee_rh(rh);
        app_zigbee_scene_on_climate((int)hub_climate_raw_temp_c(), rh);
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }
    if (kind == APP_ZB_REP_BINARY &&
        (w->type == HUB_W_CONTACT || w->type == HUB_W_MOTION || w->type == HUB_W_ONOFF ||
         w->type == HUB_W_PLUG)) {
        /* Multi-gang OnOff also emits BINARY — skip actuator path (ONOFF handles aggregate). */
        if ((w->type == HUB_W_ONOFF || w->type == HUB_W_PLUG) && b->endpoint == 0) {
            return;
        }
        bool prev = w->on;
        apply_and_refresh(b, (uint16_t)(value ? 1u : 0u));
        if (w->type == HUB_W_CONTACT || w->type == HUB_W_MOTION) {
            bool now = value != 0;
            /* Always evaluate (debounce inside scene). Edge-only missed re-sync cases. */
            (void)prev;
            app_zigbee_scene_on_sensor(w->type, (int)b->room, (int)b->slot, now);
        }
        return;
    }
    if (kind == APP_ZB_REP_ONOFF) {
        /*
         * Device-level bind (endpoint==0, multi-gang): one EP report must NOT
         * force the whole card on/off — aggregate from per-EP mask so master
         * power / fan-out doesn't stomp sibling gangs.
         */
        if (b->endpoint == 0 && ep != 0) {
            bool any = app_zigbee_gw_any_ep_on(short_addr);
            if (b->encode == APP_ZB_ENC_LEVEL) {
                apply_and_refresh(b, any ? 100u : 0u);
            } else {
                apply_and_refresh(b, any ? 1u : 0u);
            }
            return;
        }
        if (b->encode == APP_ZB_ENC_LEVEL) {
            apply_and_refresh(b, value ? 100u : 0u);
        } else {
            apply_and_refresh(b, (uint16_t)(value ? 1u : 0u));
        }
        return;
    }
    if (kind == APP_ZB_REP_LEVEL) {
        apply_and_refresh(b, (uint16_t)value);
    }
}

static esp_err_t ensure_gw(void)
{
    if (app_zigbee_gw_is_ready()) {
        return ESP_OK;
    }
    return app_zigbee_gw_start();
}

static void do_write(const bus_job_t *job)
{
    esp_err_t err = ensure_gw();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "zigbee gw: %s", esp_err_to_name(err));
        hub_model_toast("Zigbee 未就绪");
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }
    if (job->short_addr == 0) {
        ESP_LOGW(TAG, "unbound room=%d slot=%d", (int)job->room, (int)job->slot);
        hub_model_toast("未绑定 Zigbee 设备");
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }

    if (job->level) {
        err = app_zigbee_gw_ctrl_level(job->short_addr, job->ep, (uint8_t)job->value);
    } else {
        err = app_zigbee_gw_ctrl_onoff(job->short_addr, job->ep, job->value != 0);
    }

    if (err == ESP_OK) {
        app_beep_pulse(40);
        ESP_LOGI(TAG, "WR 0x%04X ep=%u %s=%u", job->short_addr, job->ep,
                 job->level ? "level" : "onoff", (unsigned)job->value);
    } else {
        ESP_LOGW(TAG, "write fail: %s", esp_err_to_name(err));
        hub_model_toast("Zigbee 写入失败");
        (void)gui_task_post_lvgl(refresh_cb, NULL);
    }
}

static void do_poll_one(int room, int slot)
{
    const app_zigbee_binding_t *b = app_zigbee_map_find(room, slot);
    if (!b || !b->poll || b->short_addr == 0) {
        return;
    }
    if (b->type == HUB_W_CONTACT || b->type == HUB_W_MOTION || b->type == HUB_W_ENV ||
        b->encode == APP_ZB_ENC_SENSOR) {
        return;
    }
    if (ensure_gw() != ESP_OK) {
        return;
    }
    uint16_t val = 0;
    bool onoff = (b->encode == APP_ZB_ENC_ONOFF);
    uint16_t nwk = app_zigbee_gw_resolve_nwk(b->short_addr);
    if (nwk == 0) {
        return;
    }
    if (nwk != b->short_addr) {
        app_zigbee_map_remap_addr(b->short_addr, nwk);
    }
    esp_err_t err = app_zigbee_gw_read_state(nwk, b->endpoint, onoff, &val);
    app_zigbee_gw_update_hub_health(err == ESP_OK, err == ESP_OK ? 90 : 20, false);
    if (err == ESP_OK) {
        apply_and_refresh(b, val);
    }
}

static void do_poll_all(void)
{
    if (!s_poll_en) {
        return;
    }
    if (ensure_gw() != ESP_OK) {
        return;
    }
    /* Join window owns the air — skip status polls until closed. */
    if (app_zigbee_gw_join_remaining_s() > 0) {
        return;
    }
    /* Control / scene bursts own the air — polling during TX causes ZCL timeouts. */
    if (air_is_busy()) {
        return;
    }
    size_t n = 0;
    const app_zigbee_binding_t *t = app_zigbee_map_table(&n);
    bool any_ok = false;
    bool any_fail = false;
    bool model_changed = false;

    /* Climate: request Temp/RH periodically so home page stays fresh. */
    static TickType_t s_clim_next;
    const bool clim_due =
        (s_clim_next == 0) || (xTaskGetTickCount() >= s_clim_next);

    for (size_t i = 0; i < n; i++) {
        if (!t[i].enabled || t[i].short_addr == 0) {
            continue;
        }
        uint16_t nwk = app_zigbee_gw_resolve_nwk(t[i].short_addr);
        if (nwk == 0) {
            continue;
        }
        if (poll_should_skip(nwk)) {
            continue; /* offline / never answers — don't starve the air */
        }
        if (t[i].type == HUB_W_ENV && clim_due) {
            (void)app_zigbee_gw_request_climate(nwk, t[i].endpoint ? t[i].endpoint : 1);
            vTaskDelay(pdMS_TO_TICKS(80));
            continue;
        }
        if (!t[i].poll || t[i].type == HUB_W_CONTACT || t[i].type == HUB_W_MOTION ||
            t[i].type == HUB_W_ENV || t[i].encode == APP_ZB_ENC_SENSOR) {
            continue; /* report-driven sensors */
        }
        uint16_t val = 0;
        bool onoff = (t[i].encode == APP_ZB_ENC_ONOFF);
        /* Do not remap mid-loop (rebuild_flat invalidates t[]). */
        esp_err_t err = app_zigbee_gw_read_state(nwk, t[i].endpoint, onoff, &val);
        if (err == ESP_OK) {
            any_ok = true;
            poll_note_result(nwk, true);
            if (app_zigbee_map_apply_val(&t[i], val)) {
                model_changed = true;
            }
        } else if (err != ESP_ERR_INVALID_STATE) {
            any_fail = true;
            poll_note_result(nwk, false);
            ESP_LOGD(TAG, "poll fail room=%d slot=%d: %s", (int)t[i].room, (int)t[i].slot,
                     esp_err_to_name(err));
        }
        /* Give APS ACKs room between polls (was 20ms — collided with next unicast). */
        vTaskDelay(pdMS_TO_TICKS(100));
    }
    if (clim_due) {
        s_clim_next = xTaskGetTickCount() + pdMS_TO_TICKS(30000); /* 30s climate refresh */
    }

    if (any_ok || any_fail) {
        app_zigbee_gw_update_hub_health(any_ok && !any_fail, any_ok ? 88 : 25, false);
    }
    if (model_changed) {
        (void)gui_task_post_lvgl(refresh_cb, NULL);
    }
}

static void do_permit_join(uint8_t sec)
{
    if (ensure_gw() != ESP_OK) {
        return;
    }
    esp_err_t err = app_zigbee_gw_permit_join(sec);
    if (err == ESP_OK) {
        hub_model_toast("已开窗:关知易棒并复位灯具");
        ESP_LOGI(TAG, "permit join %u s", (unsigned)sec);
    } else if (!app_zigbee_gw_link_ok()) {
        hub_model_toast("协调器无应答(查供电/复位)");
        ESP_LOGW(TAG, "permit join failed: coordinator UART silent");
    } else {
        hub_model_toast("允许入网失败");
    }
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

static size_t count_online_devs(void)
{
    size_t n = app_zigbee_gw_device_count();
    size_t on = 0;
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_dev_t *d = app_zigbee_gw_device_at(i);
        if (d && d->short_addr && d->online) {
            on++;
        }
    }
    return on;
}

static void do_discover(void)
{
    if (ensure_gw() != ESP_OK) {
        return;
    }
    size_t before = app_zigbee_gw_device_count();
    size_t before_on = count_online_devs();
    esp_err_t err = app_zigbee_gw_refresh_devices();
    app_zigbee_gw_log_devices();
    size_t after = app_zigbee_gw_device_count();
    size_t after_on = count_online_devs();
    if (!app_zigbee_gw_link_ok()) {
        hub_model_toast("协调器链路断开");
    } else if (err == ESP_OK) {
        char msg[HUB_TOAST_MAX];
        if (before > after) {
            snprintf(msg, sizeof(msg), "已清除 %u 台幽灵 · 在线 %u",
                     (unsigned)(before - after), (unsigned)after_on);
        } else if (before_on > after_on) {
            snprintf(msg, sizeof(msg), "离线隐藏 %u · 在线 %u",
                     (unsigned)(before_on - after_on), (unsigned)after_on);
        } else {
            snprintf(msg, sizeof(msg), "在线设备 %u 台", (unsigned)after_on);
        }
        hub_model_toast(msg);
    } else {
        hub_model_toast("设备表刷新失败");
    }
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

static void do_open_uart(void)
{
    esp_err_t err = app_zigbee_gw_open_uart();
    if (err == ESP_OK) {
        hub_model_toast("串口/链路 OK");
    } else {
        hub_model_toast("串口打开失败(查供电/复位)");
    }
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

/** Tool-style OnOff control on picked device (mode: 0=off 1=on 2=toggle). */
static void do_ctrl(const bus_job_t *job)
{
    if (ensure_gw() != ESP_OK) {
        hub_model_toast("Zigbee 未就绪");
        return;
    }
    esp_err_t err;
    const char *op = "off";
    switch (job->value) {
    case BUS_CTRL_TOGGLE:
        op = "toggle";
        err = app_zigbee_gw_ctrl_toggle(job->short_addr, job->ep);
        break;
    case BUS_CTRL_ON:
        op = "on";
        err = app_zigbee_gw_ctrl_onoff(job->short_addr, job->ep, true);
        break;
    default:
        err = app_zigbee_gw_ctrl_onoff(job->short_addr, job->ep, false);
        break;
    }
    if (err == ESP_OK) {
        app_beep_pulse(40);
        char msg[HUB_TOAST_MAX];
        snprintf(msg, sizeof(msg), "0x%04X %s 已发送", job->short_addr, op);
        hub_model_toast(msg);
    } else {
        char msg[HUB_TOAST_MAX];
        snprintf(msg, sizeof(msg), "0x%04X %s 失败:%s", job->short_addr, op,
                 esp_err_to_name(err));
        hub_model_toast(msg);
    }
}

static void do_identify(const bus_job_t *job)
{
    if (ensure_gw() != ESP_OK || job->short_addr == 0) {
        return;
    }
    /* Identify blocks the worker — skip if a scene/control burst already owns the air. */
    if (s_q && uxQueueMessagesWaiting(s_q) > 2) {
        ESP_LOGW(TAG, "identify skipped 0x%04X — queue busy", job->short_addr);
        return;
    }
    uint8_t times = (uint8_t)job->value;
    if (times < 1) {
        times = 2;
    }
    if (times > 2) {
        times = 2; /* was up to 8 — blocked worker for seconds under scene load */
    }
    for (uint8_t i = 0; i < times; i++) {
        if (s_q && uxQueueMessagesWaiting(s_q) > 2) {
            ESP_LOGW(TAG, "identify abort 0x%04X — control arrived", job->short_addr);
            break;
        }
        (void)app_zigbee_gw_ctrl_onoff(job->short_addr, job->ep, true);
        vTaskDelay(pdMS_TO_TICKS(300));
        (void)app_zigbee_gw_ctrl_onoff(job->short_addr, job->ep, false);
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    mark_air_busy_ms(1500);
    app_beep_pulse(40);
    hub_model_toast("识别闪烁完成");
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

static void do_query_eps(uint16_t nwk)
{
    if (ensure_gw() != ESP_OK || nwk == 0) {
        hub_model_toast(nwk ? "Zigbee 未就绪" : "请先点选设备");
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }
    esp_err_t err = app_zigbee_gw_query_eps(nwk);
    hub_model_toast(err == ESP_OK ? "已查端点(看串口日志)" : "查端点失败");
    app_zigbee_gw_log_devices();
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

static void do_query_mac(uint16_t nwk)
{
    if (ensure_gw() != ESP_OK || nwk == 0) {
        hub_model_toast(nwk ? "Zigbee 未就绪" : "请先点选设备");
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }
    esp_err_t err = app_zigbee_gw_query_mac(nwk);
    hub_model_toast(err == ESP_OK ? "已查MAC(看串口日志)" : "查MAC失败");
    app_zigbee_gw_log_devices();
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

static void do_query_simple(uint16_t nwk, uint8_t ep)
{
    if (ensure_gw() != ESP_OK || nwk == 0) {
        hub_model_toast(nwk ? "Zigbee 未就绪" : "请先点选设备");
        (void)gui_task_post_lvgl(refresh_cb, NULL);
        return;
    }
    esp_err_t err = app_zigbee_gw_query_simple(nwk, ep);
    hub_model_toast(err == ESP_OK ? "已查类型(看串口日志)" : "查类型失败");
    app_zigbee_gw_log_devices();
    (void)gui_task_post_lvgl(refresh_cb, NULL);
}

static void bus_worker(void *arg)
{
    (void)arg;
    TickType_t next_poll = xTaskGetTickCount() + pdMS_TO_TICKS(s_poll_ms);
    bus_job_t job;

    for (;;) {
        TickType_t now = xTaskGetTickCount();
        TickType_t wait = (next_poll > now) ? (next_poll - now) : 0;
        if (xQueueReceive(s_q, &job, wait) == pdTRUE) {
            if (bus_cmd_is_air_tx(job.cmd)) {
                absorb_newer_air_jobs(&job);
            }
            if (job.cmd == BUS_CMD_WRITE) {
                do_write(&job);
                mark_air_busy();
                vTaskDelay(pdMS_TO_TICKS(tx_gap_ms()));
            } else if (job.cmd == BUS_CMD_POLL_ONE) {
                if (!air_is_busy()) {
                    do_poll_one(job.room, job.slot);
                }
            } else if (job.cmd == BUS_CMD_POLL_ALL) {
                do_poll_all();
                next_poll = xTaskGetTickCount() + pdMS_TO_TICKS(s_poll_ms);
            } else if (job.cmd == BUS_CMD_PERMIT_JOIN) {
                do_permit_join(job.join_sec);
            } else if (job.cmd == BUS_CMD_DISCOVER) {
                do_discover();
            } else if (job.cmd == BUS_CMD_OPEN_UART) {
                do_open_uart();
            } else if (job.cmd == BUS_CMD_QUERY_EPS) {
                do_query_eps(job.short_addr);
            } else if (job.cmd == BUS_CMD_QUERY_MAC) {
                do_query_mac(job.short_addr);
            } else if (job.cmd == BUS_CMD_QUERY_SIMPLE) {
                do_query_simple(job.short_addr, job.ep);
            } else if (job.cmd == BUS_CMD_CTRL) {
                do_ctrl(&job);
                mark_air_busy();
                vTaskDelay(pdMS_TO_TICKS(tx_gap_ms()));
            } else if (job.cmd == BUS_CMD_COLOR_HS) {
                if (ensure_gw() == ESP_OK) {
                    (void)app_zigbee_gw_ctrl_color_hs(job.short_addr, job.ep, job.hue, job.sat);
                }
                mark_air_busy();
                vTaskDelay(pdMS_TO_TICKS(tx_gap_ms()));
            } else if (job.cmd == BUS_CMD_COLOR_TEMP) {
                if (ensure_gw() == ESP_OK) {
                    (void)app_zigbee_gw_ctrl_color_temp(job.short_addr, job.ep, job.value);
                }
                mark_air_busy();
                vTaskDelay(pdMS_TO_TICKS(tx_gap_ms()));
            } else if (job.cmd == BUS_CMD_IDENTIFY) {
                do_identify(&job);
                mark_air_busy();
            }
            continue;
        }
        if (!air_is_busy()) {
            do_poll_all();
        }
        next_poll = xTaskGetTickCount() + pdMS_TO_TICKS(s_poll_ms);
    }
}

esp_err_t app_bus_bridge_start(void)
{
#if !(defined(CONFIG_APP_ENABLE_ZIGBEE_GW) && CONFIG_APP_ENABLE_ZIGBEE_GW)
    ESP_LOGW(TAG, "APP_ENABLE_ZIGBEE_GW off — bridge not started");
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (s_q != NULL) {
        return ESP_OK;
    }
    ESP_LOGI(TAG, "boot: map");
    (void)app_zigbee_map_init();
    ESP_LOGI(TAG, "boot: scene");
    (void)app_zigbee_scene_init();
    ESP_LOGI(TAG, "boot: auto");
    (void)app_zigbee_auto_init();
    ESP_LOGI(TAG, "boot: gw_start");
    esp_err_t gerr = app_zigbee_gw_start();
    if (gerr != ESP_OK) {
        ESP_LOGW(TAG, "gw start: %s", esp_err_to_name(gerr));
    }
    app_zigbee_gw_set_report_cb(on_zb_report, NULL);

    s_q = xQueueCreate(BUS_Q_DEPTH, sizeof(bus_job_t));
    if (s_q == NULL) {
        return ESP_ERR_NO_MEM;
    }
    BaseType_t ok = xTaskCreate(bus_worker, "bus_bridge", 6144, NULL, 5, &s_task);
    if (ok != pdPASS) {
        vQueueDelete(s_q);
        s_q = NULL;
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "Zigbee bridge started (poll=%s every %lu ms)", s_poll_en ? "on" : "off",
             (unsigned long)s_poll_ms);
    return ESP_OK;
#endif
}

bool app_bus_bridge_post_write(uint8_t slave, uint16_t addr, uint16_t value)
{
    if (s_q == NULL) {
        return false;
    }
    bus_job_t job = {
        .cmd = BUS_CMD_WRITE,
        .short_addr = addr,
        .ep = slave ? slave : 1,
        .value = value,
        .room = -1,
        .slot = -1,
        .level = (value > 1), /* heuristic: >1 → level */
    };
    return queue_send_job(&job);
}

bool app_bus_bridge_notify_widget_ep(int room, int slot, uint8_t ep_override)
{
    if (s_q == NULL) {
        return false;
    }
    const app_zigbee_binding_t *b = app_zigbee_map_find(room, slot);
    if (!b) {
        return false;
    }
    hub_widget_t *w = hub_model_widget_by_slot(room, slot);
    if (!w) {
        return false;
    }
    uint16_t val = 0;
    if (!app_zigbee_map_encode(b, w, &val)) {
        return false;
    }
    uint16_t nwk = app_zigbee_gw_resolve_nwk(b->short_addr);
    if (nwk == 0) {
        return false;
    }
    if (nwk != b->short_addr) {
        app_zigbee_map_remap_addr(b->short_addr, nwk);
    }
    uint8_t ep = ep_override ? ep_override : b->endpoint;
    bus_job_t job = {
        .cmd = BUS_CMD_WRITE,
        .short_addr = nwk,
        .ep = ep,
        .value = val,
        .room = (int8_t)room,
        .slot = (int8_t)slot,
        .level = (b->encode == APP_ZB_ENC_LEVEL),
    };
    bool ok = queue_send_job(&job);
    /* RGB: also push Hue/Sat after brightness/onoff (skip when off). */
    if (ok && w->type == HUB_W_RGB && w->on && val != 0) {
        uint8_t zh = (uint8_t)((w->hue * 254) / 360);
        uint8_t zs = (uint8_t)((w->sat * 254) / 100);
        if (zs < 1) {
            zs = 254; /* full sat default when unset */
        }
        bus_job_t cj = {
            .cmd = BUS_CMD_COLOR_HS,
            .short_addr = nwk,
            .ep = ep,
            .hue = zh,
            .sat = zs,
        };
        (void)queue_send_job(&cj);
    }
    return ok;
}

bool app_bus_bridge_notify_widget(int room, int slot)
{
    return app_bus_bridge_notify_widget_ep(room, slot, 0);
}

static bool widget_is_room_controllable(hub_wtype_t t)
{
    return t == HUB_W_ONOFF || t == HUB_W_DIMMER || t == HUB_W_RGB || t == HUB_W_PLUG ||
           t == HUB_W_FAN;
}

bool app_bus_bridge_notify_room(int room)
{
    if (room < 0 || room >= HUB_ROOM_COUNT || s_q == NULL) {
        return false;
    }
    app_bus_bridge_hold_air(0);
    bool any = false;
    for (int s = 0; s < HUB_WIDGET_MAX; s++) {
        const app_zigbee_binding_t *b = app_zigbee_map_find(room, s);
        if (!b || b->short_addr == 0 || b->encode == APP_ZB_ENC_SENSOR) {
            continue;
        }
        if (!widget_is_room_controllable(b->type)) {
            continue;
        }
        if (app_bus_bridge_notify_widget(room, s)) {
            any = true;
        }
    }
    return any;
}

bool app_bus_bridge_room_lights(int room, bool on)
{
    if (room < 0 || room >= HUB_ROOM_COUNT) {
        return false;
    }
    hub_model_t *m = hub_model();
    if (!m) {
        return false;
    }
    for (int s = 0; s < m->widget_count[room] && s < HUB_WIDGET_MAX; s++) {
        hub_widget_t *w = &m->widgets[room][s];
        if (!w->enabled || !widget_is_room_controllable(w->type)) {
            continue;
        }
        w->on = on;
        if (!on && (w->type == HUB_W_DIMMER || w->type == HUB_W_RGB)) {
            w->level = 0;
        } else if (on && (w->type == HUB_W_DIMMER || w->type == HUB_W_RGB) && w->level < 1) {
            w->level = 80;
        }
    }
    hub_model_sync_legacy();
    return app_bus_bridge_notify_room(room);
}

bool app_bus_bridge_sync_scene(void)
{
    bool any = false;
    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
        if (app_bus_bridge_notify_room(r)) {
            any = true;
        }
    }
    return any;
}

void app_bus_bridge_set_poll_enable(bool on)
{
    s_poll_en = on;
}

void app_bus_bridge_set_poll_ms(uint32_t ms)
{
    if (ms < 500) {
        ms = 500;
    }
    s_poll_ms = ms;
}

esp_err_t app_bus_bridge_permit_join(uint8_t seconds)
{
    if (s_q == NULL) {
        /* allow direct call before start */
        esp_err_t err = ensure_gw();
        if (err != ESP_OK) {
            return err;
        }
        return app_zigbee_gw_permit_join(seconds ? seconds : 60);
    }
    bus_job_t job = {
        .cmd = BUS_CMD_PERMIT_JOIN,
        .join_sec = seconds ? seconds : 60,
    };
    return xQueueSend(s_q, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_discover(void)
{
    if (s_q == NULL) {
        esp_err_t err = ensure_gw();
        if (err != ESP_OK) {
            return err;
        }
        err = app_zigbee_gw_refresh_devices();
        app_zigbee_gw_log_devices();
        return err;
    }
    bus_job_t job = {.cmd = BUS_CMD_DISCOVER};
    return xQueueSend(s_q, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_bind(uint16_t short_addr, uint8_t ep, int room, int slot)
{
    return app_zigbee_gw_bind_to_slot(short_addr, ep, room, slot);
}

esp_err_t app_bus_bridge_open_uart(void)
{
    if (s_q == NULL) {
        return app_zigbee_gw_open_uart();
    }
    bus_job_t job = {.cmd = BUS_CMD_OPEN_UART};
    return xQueueSend(s_q, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_query_eps(uint16_t short_addr)
{
    if (s_q == NULL) {
        return app_zigbee_gw_query_eps(short_addr);
    }
    bus_job_t job = {.cmd = BUS_CMD_QUERY_EPS, .short_addr = short_addr};
    return xQueueSend(s_q, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_query_mac(uint16_t short_addr)
{
    if (s_q == NULL) {
        return app_zigbee_gw_query_mac(short_addr);
    }
    bus_job_t job = {.cmd = BUS_CMD_QUERY_MAC, .short_addr = short_addr};
    return xQueueSend(s_q, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_ctrl_onoff(uint16_t short_addr, uint8_t ep, uint8_t mode)
{
    if (s_q == NULL) {
        /* No worker yet (should not happen after start) — direct call. */
        if (mode == BUS_CTRL_TOGGLE) {
            return app_zigbee_gw_ctrl_toggle(short_addr, ep);
        }
        return app_zigbee_gw_ctrl_onoff(short_addr, ep, mode == BUS_CTRL_ON);
    }
    bus_job_t job = {
        .cmd = BUS_CMD_CTRL,
        .short_addr = short_addr,
        .ep = ep, /* 0 = device-level (all Active_EPs) */
        .value = (mode <= BUS_CTRL_TOGGLE) ? mode : BUS_CTRL_TOGGLE,
    };
    return queue_send_job(&job) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_query_simple(uint16_t short_addr, uint8_t ep)
{
    if (s_q == NULL) {
        return app_zigbee_gw_query_simple(short_addr, ep);
    }
    bus_job_t job = {
        .cmd = BUS_CMD_QUERY_SIMPLE,
        .short_addr = short_addr,
        .ep = ep ? ep : 1,
    };
    return xQueueSend(s_q, &job, 0) == pdTRUE ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_ctrl_level(uint16_t short_addr, uint8_t ep, uint8_t level_0_100)
{
    if (s_q == NULL) {
        return app_zigbee_gw_ctrl_level(short_addr, ep, level_0_100);
    }
    bus_job_t job = {
        .cmd = BUS_CMD_WRITE,
        .short_addr = short_addr,
        .ep = ep,
        .value = level_0_100,
        .level = true,
    };
    return queue_send_job(&job) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_ctrl_color_hs(uint16_t short_addr, uint8_t ep, uint8_t hue_0_254,
                                       uint8_t sat_0_254)
{
    if (s_q == NULL) {
        return app_zigbee_gw_ctrl_color_hs(short_addr, ep, hue_0_254, sat_0_254);
    }
    bus_job_t job = {
        .cmd = BUS_CMD_COLOR_HS,
        .short_addr = short_addr,
        .ep = ep,
        .hue = hue_0_254,
        .sat = sat_0_254,
    };
    return queue_send_job(&job) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_ctrl_color_temp(uint16_t short_addr, uint8_t ep, uint16_t mireds)
{
    if (s_q == NULL) {
        return app_zigbee_gw_ctrl_color_temp(short_addr, ep, mireds);
    }
    bus_job_t job = {
        .cmd = BUS_CMD_COLOR_TEMP,
        .short_addr = short_addr,
        .ep = ep,
        .value = mireds,
    };
    return queue_send_job(&job) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_identify_blink(uint16_t short_addr, uint8_t ep, uint8_t times)
{
    if (s_q == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (air_is_busy() || uxQueueMessagesWaiting(s_q) > 2) {
        ESP_LOGW(TAG, "identify deferred/drop 0x%04X — air busy", short_addr);
        return ESP_ERR_INVALID_STATE;
    }
    bus_job_t job = {
        .cmd = BUS_CMD_IDENTIFY,
        .short_addr = short_addr,
        .ep = ep,
        .value = times ? times : 2,
    };
    if (job.value > 2) {
        job.value = 2;
    }
    return queue_send_job(&job) ? ESP_OK : ESP_ERR_TIMEOUT;
}

esp_err_t app_bus_bridge_bind_device(uint16_t short_addr, uint8_t ep, int room)
{
    return app_bus_bridge_bind_device_as(short_addr, ep, room, HUB_W_TYPE_COUNT);
}

esp_err_t app_bus_bridge_bind_device_as(uint16_t short_addr, uint8_t ep, int room,
                                        hub_wtype_t force_type)
{
    hub_wtype_t type = HUB_W_ONOFF;
    char zh[16] = {0};
    char en[16] = {0};
    uint16_t profile = 0x0104;
    uint16_t devid = 0x0100;
    short_addr = app_zigbee_gw_resolve_nwk(short_addr);
    if (short_addr == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    uint16_t in_cl = 0;
    size_t n = app_zigbee_gw_device_count();
    for (size_t i = 0; i < n; i++) {
        const app_zigbee_dev_t *d = app_zigbee_gw_device_at(i);
        if (d && d->short_addr == short_addr) {
            profile = d->profile_id ? d->profile_id : 0x0104;
            devid = d->device_id ? d->device_id : 0x0100;
            in_cl = d->in_cl_mask;
            break;
        }
    }
    app_zb_encode_t enc;
    app_zigbee_classify_ex(profile, devid, in_cl, &type, &enc, zh, sizeof(zh), en, sizeof(en));
    (void)enc;
    if (force_type < HUB_W_TYPE_COUNT) {
        type = force_type;
        const char *lab = hub_model_wtype_label(type);
        if (lab) {
            strncpy(zh, lab, sizeof(zh) - 1);
            strncpy(en, lab, sizeof(en) - 1);
        }
    }
    /* ep=0 keeps device-level bind (room widget fans out to all gangs). */
    esp_err_t err = app_zigbee_map_bind_device(room, short_addr, ep, type, zh, en);
    if (err == ESP_OK) {
        app_zigbee_scene_sync_map();
        /* Toast from UI layer with room name — avoid double toast + mid-nav refresh. */
    }
    return err;
}
