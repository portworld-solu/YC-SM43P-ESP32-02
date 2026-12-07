/**
 * @file app_zigbee_gw.c
 * @brief UART session for ZYZBP008 — auto-detect Zhiyi 0xFE vs Silabs ASH/EZSP-NCP.
 *
 * YC-S3-02 hardware after nRST replies with ASH RSTACK (1A C1 02 02 9B 7B 7E),
 * i.e. EZSP-NCP firmware — not the Zhiyi FE host protocol used by the PC test tool
 * on Zhiyi-flashed dongles.
 */
#include "app_zigbee_gw.h"
#include "app_zigbee_ash.h"
#include "app_zigbee_ezsp.h"
#include "app_zigbee_gw_frame.h"
#include "app_zigbee_gw_proto.h"
#include "app_zigbee_map.h"

#include "app_coexist.h"
#include "board_io_expander.h"
#include "board_uart_mux.h"
#include "gui_task.h"
#include "hub_model.h"
#include "hub_ui.h"

#include "sdkconfig.h"

#include "driver/gpio.h"
#include "driver/uart.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "zb_gw";

#define ZB_UART_NUM UART_NUM_0
#define ZB_TX_GPIO  GPIO_NUM_43
#define ZB_RX_GPIO  GPIO_NUM_44
#define ZB_RX_ACC   192
#define ZB_TX_MAX   APP_ZB_FRAME_MAX_LEN

#ifndef CONFIG_APP_ZIGBEE_UART_BAUD
#define CONFIG_APP_ZIGBEE_UART_BAUD 115200
#endif

#if defined(CONFIG_APP_ENABLE_ZIGBEE) && CONFIG_APP_ENABLE_ZIGBEE

static SemaphoreHandle_t s_mutex;
static TaskHandle_t s_rx_task;
static bool s_ready;
static bool s_uart_ok;
static bool s_link_ok;
static bool s_net_up;
static int s_baud = CONFIG_APP_ZIGBEE_UART_BAUD;
static uint8_t s_seq;

typedef enum {
    APP_ZB_PROTO_UNKNOWN = 0,
    APP_ZB_PROTO_ZHIYI = 1,
    APP_ZB_PROTO_ASH_EZSP = 2,
} app_zb_proto_t;

static app_zb_proto_t s_proto;
static app_ash_rx_t s_ash_rx;
static uint8_t s_ash_frm_tx; /* next frmNum to send */
static uint8_t s_ash_ack_rx; /* next frmNum expected from NCP */
static uint8_t s_ezsp_seq;
static bool s_ash_got_rstack;
static bool s_ash_got_ezsp_ver;
static bool s_ezsp_got_resp;
static uint8_t s_ezsp_wait_seq;
static uint16_t s_ezsp_wait_frame_id; /**< latch RSP for this id only (CBs share seq) */
static uint8_t s_ezsp_ver_payload[16];
static size_t s_ezsp_ver_len;
static uint8_t s_ezsp_proto_ver;   /**< negotiated, e.g. 13 for 7.4.5 */
static bool s_ezsp_ext;            /**< use 2-byte FC+ID after version */
static uint8_t s_ezsp_last_params[64];
static size_t s_ezsp_last_params_len;
static uint16_t s_ezsp_last_frame_id;
static uint8_t s_zcl_seq;
static uint8_t s_zdo_seq;
static uint8_t s_radio_channel;          /**< last known 11..26 */
static TickType_t s_join_until_tick;     /**< join window end (for UI/log only) */
static size_t s_join_start_dev_n;        /**< device count when window opened */
static bool s_join_nag_logged;            /**< rate-limit re-click log spam */
static TickType_t s_join_hb_tick;         /**< join-window heartbeat (Silicon wait log) */
static uint8_t s_tc_policy_idle;          /**< TC policy restored after permit (bellows) */
static volatile bool s_tc_policy_restore_pending; /**< defer setPolicy — not from ASH CB */
static volatile bool s_join_closing;              /**< skip ASH resync during soft close */
static volatile bool s_join_close_done;           /**< idempotent close — stop OPENED/CLOSED storm */
static volatile bool s_force_local_close_pending; /**< NETWORK_OPENED after close → local permit(0) */
static volatile bool s_reopen_permit_pending;     /**< spurious CLOSED during window → re-permit */
static uint8_t s_join_ash_fails;                  /**< consecutive ASH timeouts during join */
static bool s_ep_added;                           /**< HA endpoint registered on NCP (cleared on RST) */
static bool s_ash_nak_seen;                       /**< NAK received — prefer soft-resync */
static volatile bool s_ash_resync_busy;           /**< block concurrent EZSP while soft-resync */
static TickType_t s_ash_resync_cooldown_until;    /**< min gap between soft-resync storms */

/** Classic well-known TC link key (ZigBeeAlliance09) — form + transient join table. */
static const uint8_t k_zba09[16] = {'Z', 'i', 'g', 'B', 'e', 'e', 'A', 'l',
                                    'l', 'i', 'a', 'n', 'c', 'e', '0', '9'};
static bool s_ezsp_cb_pending;           /**< NCP set callbackPending — pull once */
static volatile bool s_scan_done;
static volatile uint8_t s_scan_energy_hits; /**< channels with energy > noise floor */
static volatile uint8_t s_scan_net_hits;    /**< foreign Zigbee beacons heard */
static volatile uint8_t s_scan_foreign_open; /**< foreign nets seen with allowJoin=1 */
static volatile uint32_t s_scan_foreign_mask; /**< bit (ch-11) set = foreign coordinator heard */
static int8_t s_scan_energy_best;          /**< strongest energy sample (dBm) */
static uint8_t s_scan_energy_best_ch;
static int8_t s_scan_energy_ch[27];        /**< per-channel RSSI; 0x80 = no sample */
/** Serialize bringup/open_uart — concurrent start+UI「打开串口」was double-RST/FE mid-ASH. */
static portMUX_TYPE s_bringup_spin = portMUX_INITIALIZER_UNLOCKED;
static volatile bool s_bringup_busy;
/** ZCL attr read latch (Read Attributes Response / Report from NCP). */
static volatile bool s_attr_got;
static volatile uint16_t s_attr_val;
static uint16_t s_attr_nwk;
static uint8_t s_attr_ep;
static uint16_t s_attr_cluster;

static app_zigbee_dev_t s_devs[APP_ZB_DEV_MAX];
static size_t s_dev_n;

static app_zigbee_report_cb_t s_report_cb;
static void *s_report_user;

/* RX reassembly */
static uint8_t s_rx_acc[ZB_RX_ACC];
static size_t s_rx_len;

/** Wait for local ACK (|0x40) vs remote data (|0x80). Tool logs: GET_EPS → 43 then 83. */
typedef enum {
    APP_ZB_WAIT_LOCAL = 0,
    APP_ZB_WAIT_REMOTE = 1,
} app_zb_wait_kind_t;

/* Pending sync wait (filled under mutex by dispatch) */
static bool s_wait_active;
static uint8_t s_wait_seq;
static uint8_t s_wait_cmd0;
static uint8_t s_wait_cmd1_base;
static app_zb_wait_kind_t s_wait_kind;
static uint16_t s_wait_nwk;
static bool s_wait_matched;
static uint8_t s_wait_status; /* first data byte when present */
static uint8_t s_wait_payload[64];
static size_t s_wait_payload_len;

/* Deferred queries (tool: GET_EPS → GET_MAC → GET_SIMPLE → ctrl) */
static uint16_t s_pending_nwk[APP_ZB_DEV_MAX];
static size_t s_pending_n;
static uint16_t s_pending_ieee_nwk[APP_ZB_DEV_MAX];
static size_t s_pending_ieee_n;
static uint16_t s_pending_simple_nwk[APP_ZB_DEV_MAX];
static uint8_t s_pending_simple_ep[APP_ZB_DEV_MAX];
static size_t s_pending_simple_n;

/* 知易手册: 传感器入网后 ~60s 内 Bind + Configure Reporting + 写 CIE */
#define SENSOR_SETUP_MAX 24
typedef enum {
    SENSOR_ACT_BIND = 0,
    SENSOR_ACT_CFG_RPT,
    SENSOR_ACT_CIE,
} sensor_act_kind_t;
typedef struct {
    uint16_t nwk;
    uint8_t ep;
    uint8_t kind;    /**< sensor_act_kind_t */
    uint16_t cluster;
} sensor_act_t;
static sensor_act_t s_sensor_acts[SENSOR_SETUP_MAX];
static size_t s_sensor_act_n;
static uint8_t s_coord_eui[8];
static bool s_coord_eui_ok;

static void hub_refresh_cb(void *arg)
{
    (void)arg;
    /* Soft+coalesced — hard refresh from prune/health storms tears the join page. */
    hub_ui_notify_soft();
}

static void log_frame_hex(const char *dir, const uint8_t *buf, size_t n)
{
    if (!buf || n == 0) {
        return;
    }
    char line[192];
    size_t pos = 0;
    for (size_t i = 0; i < n && pos + 4 < sizeof(line); i++) {
        int w = snprintf(line + pos, sizeof(line) - pos, "%02X%s", buf[i],
                         (i + 1 < n) ? " " : "");
        if (w <= 0) {
            break;
        }
        pos += (size_t)w;
    }
    line[sizeof(line) - 1] = '\0';
    ESP_LOGI(TAG, "%s %s", dir, line);
}

/** dir is typically "ZB-TX" / "ZB-RX" so serial logs are easy to scan. */
static void zb_log_hex(const char *dir, const uint8_t *buf, size_t n)
{
    log_frame_hex(dir, buf, n);
}

void app_zigbee_gw_update_hub_health(bool link_ok, int health, bool post_ui_refresh)
{
    hub_model_t *m = hub_model();
    if (m == NULL) {
        return;
    }
    int idx = 2;
    for (int i = 0; i < HUB_PROTO_COUNT; i++) {
        if (m->protos[i].id != NULL && strcmp(m->protos[i].id, "zigbee") == 0) {
            idx = i;
            break;
        }
    }
    m->protos[idx].ok = link_ok;
    m->protos[idx].health = health;
    if (post_ui_refresh) {
        (void)gui_task_post_lvgl(hub_refresh_cb, NULL);
    }
}

static uint8_t next_seq(void)
{
    s_seq++;
    if (s_seq == 0) {
        s_seq = 1;
    }
    return s_seq;
}

static esp_err_t uart_open(int baud)
{
    const bool already = uart_is_driver_installed(ZB_UART_NUM);
    if (!already) {
        esp_err_t err = uart_driver_install(ZB_UART_NUM, 2048, 2048, 0, NULL, 0);
        if (err != ESP_OK && err != ESP_ERR_INVALID_STATE) {
            return err;
        }
    }
    uart_config_t cfg = {
        .baud_rate = baud,
        .data_bits = UART_DATA_8_BITS,
        .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1,
        .flow_ctrl = UART_HW_FLOWCTRL_DISABLE,
        .source_clk = UART_SCLK_DEFAULT,
    };
    ESP_RETURN_ON_ERROR(uart_param_config(ZB_UART_NUM, &cfg), TAG, "param");
    if (!already) {
        gpio_set_pull_mode(ZB_RX_GPIO, GPIO_PULLUP_ONLY);
        ESP_RETURN_ON_ERROR(
            uart_set_pin(ZB_UART_NUM, ZB_TX_GPIO, ZB_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE),
            TAG, "set_pin");
    }
    uart_flush(ZB_UART_NUM);
    uart_flush_input(ZB_UART_NUM);
    s_uart_ok = true;
    s_baud = baud;
    s_rx_len = 0;
    return ESP_OK;
}

static int uart_read_raw(uint8_t *buf, size_t cap, int wait_ms)
{
    if (cap == 0) {
        return 0;
    }
    int n = uart_read_bytes(ZB_UART_NUM, buf, cap, pdMS_TO_TICKS(wait_ms));
    return (n < 0) ? 0 : n;
}

static bool mac_is_zero(const uint8_t mac[8])
{
    if (mac == NULL) {
        return true;
    }
    for (int i = 0; i < 8; i++) {
        if (mac[i] != 0) {
            return false;
        }
    }
    return true;
}

static app_zigbee_dev_t *dev_find_addr(uint16_t addr)
{
    for (size_t i = 0; i < s_dev_n; i++) {
        if (s_devs[i].short_addr == addr) {
            return &s_devs[i];
        }
    }
    return NULL;
}

static app_zigbee_dev_t *dev_find_mac(const uint8_t mac[8])
{
    if (mac_is_zero(mac)) {
        return NULL;
    }
    for (size_t i = 0; i < s_dev_n; i++) {
        if (!mac_is_zero(s_devs[i].mac) && memcmp(s_devs[i].mac, mac, 8) == 0) {
            return &s_devs[i];
        }
    }
    return NULL;
}

static void dev_add_ep(app_zigbee_dev_t *d, uint8_t ep)
{
    if (d == NULL || ep == 0 || ep == APP_ZB_EP_GREEN_POWER) {
        return;
    }
    for (uint8_t i = 0; i < d->ep_count; i++) {
        if (d->eps[i] == ep) {
            return;
        }
    }
    if (d->ep_count < APP_ZB_EP_MAX) {
        d->eps[d->ep_count++] = ep;
    }
    if (d->endpoint == 0) {
        d->endpoint = ep;
    }
}

/** old→new NWK aliases so UI/bindings with stale addr still resolve. */
#define NWK_ALIAS_MAX 24
static struct {
    uint16_t old_nwk;
    uint16_t new_nwk;
} s_nwk_alias[NWK_ALIAS_MAX];
static uint8_t s_nwk_alias_i;

static void nwk_alias_note(uint16_t old_nwk, uint16_t new_nwk)
{
    if (old_nwk == 0 || new_nwk == 0 || old_nwk == new_nwk) {
        return;
    }
    s_nwk_alias[s_nwk_alias_i % NWK_ALIAS_MAX].old_nwk = old_nwk;
    s_nwk_alias[s_nwk_alias_i % NWK_ALIAS_MAX].new_nwk = new_nwk;
    s_nwk_alias_i++;
}

static uint16_t nwk_resolve(uint16_t nwk)
{
    if (nwk == 0) {
        return 0;
    }
    if (dev_find_addr(nwk) != NULL) {
        return nwk;
    }
    uint16_t cur = nwk;
    for (int hop = 0; hop < 8; hop++) {
        bool hit = false;
        for (uint8_t i = 0; i < NWK_ALIAS_MAX; i++) {
            if (s_nwk_alias[i].old_nwk == cur && s_nwk_alias[i].new_nwk != 0) {
                cur = s_nwk_alias[i].new_nwk;
                hit = true;
                break;
            }
        }
        if (!hit) {
            break;
        }
        if (dev_find_addr(cur) != NULL) {
            return cur;
        }
    }
    return nwk;
}

uint16_t app_zigbee_gw_resolve_nwk(uint16_t short_addr)
{
    return nwk_resolve(short_addr);
}

/** One row per physical device (EUI64). Extra Active_EPs merge into eps[]. */
static app_zigbee_dev_t *dev_upsert(uint16_t addr, uint8_t ep, uint8_t node_type, const uint8_t mac[8])
{
    if (addr == 0) {
        return NULL;
    }
    if (ep == 0) {
        ep = 1;
    }

    app_zigbee_dev_t *d = NULL;
    if (!mac_is_zero(mac)) {
        d = dev_find_mac(mac);
        if (d != NULL && d->short_addr != addr) {
            uint16_t old = d->short_addr;
            ESP_LOGI(TAG, "device rejoin MAC merge: NWK 0x%04X → 0x%04X", old, addr);
            nwk_alias_note(old, addr);
            app_zigbee_map_remap_addr(old, addr);
            d->short_addr = addr;
        }
    }
    if (d == NULL) {
        d = dev_find_addr(addr);
    }
    if (d == NULL) {
    if (s_dev_n >= APP_ZB_DEV_MAX) {
        ESP_LOGW(TAG, "device table full");
            return NULL;
    }
        d = &s_devs[s_dev_n++];
    memset(d, 0, sizeof(*d));
    d->short_addr = addr;
        snprintf(d->name, sizeof(d->name), "0x%04X", addr);
    }

    /* Do NOT set online here — child-table / query upserts are not live proof.
     * Presence is mark_seen() from join, ZCL traffic, or successful ZDO rsp. */
    d->short_addr = addr;
    if (node_type) {
        d->node_type = node_type;
    }
    if (!mac_is_zero(mac)) {
        memcpy(d->mac, mac, 8);
        /* Drop stale rows that share this MAC under a different NWK (race). */
        for (size_t i = 0; i < s_dev_n; ) {
            if (&s_devs[i] != d && !mac_is_zero(s_devs[i].mac) &&
                memcmp(s_devs[i].mac, mac, 8) == 0) {
                ESP_LOGI(TAG, "drop ghost NWK=0x%04X (same MAC as 0x%04X)", s_devs[i].short_addr,
                         addr);
                if (i + 1 < s_dev_n) {
                    s_devs[i] = s_devs[s_dev_n - 1];
                }
                s_dev_n--;
                continue;
            }
            i++;
        }
    }
    dev_add_ep(d, ep);
    return d;
}

/** Fan-out helper: collect endpoints for device-level control (ep==0). */
static size_t dev_ctrl_eps(uint16_t short_addr, uint8_t ep, uint8_t out[APP_ZB_EP_MAX])
{
    short_addr = nwk_resolve(short_addr);
    if (ep != 0) {
        out[0] = ep;
        return 1;
    }
    app_zigbee_dev_t *d = dev_find_addr(short_addr);
    if (d != NULL && d->ep_count > 0) {
        size_t n = d->ep_count;
        if (n > APP_ZB_EP_MAX) {
            n = APP_ZB_EP_MAX;
        }
        memcpy(out, d->eps, n);
        return n;
    }
    out[0] = 1;
    return 1;
}

/** Gap between multi-EP unicasts so NCP does not return 0x72 (MAX_MESSAGE_LIMIT). */
#define ZB_EP_FANOUT_GAP_MS 70

static void ep_fanout_pace(size_t index)
{
    if (index > 0) {
        vTaskDelay(pdMS_TO_TICKS(ZB_EP_FANOUT_GAP_MS));
    }
}

static int ep_index_of(const app_zigbee_dev_t *d, uint8_t ep)
{
    if (!d || ep == 0) {
        return -1;
    }
    for (uint8_t i = 0; i < d->ep_count && i < APP_ZB_EP_MAX; i++) {
        if (d->eps[i] == ep) {
            return (int)i;
        }
    }
    return -1;
}

void app_zigbee_gw_ep_note_onoff(uint16_t short_addr, uint8_t ep, bool on)
{
    short_addr = nwk_resolve(short_addr);
    app_zigbee_dev_t *d = dev_find_addr(short_addr);
    if (!d) {
        return;
    }
    if (ep == 0) {
        /* Device-level: paint every known EP the same. */
        uint8_t mask = 0;
        for (uint8_t i = 0; i < d->ep_count && i < APP_ZB_EP_MAX; i++) {
            mask |= (uint8_t)(1u << i);
        }
        d->on_known |= mask;
        if (on) {
            d->on_mask |= mask;
        } else {
            d->on_mask &= (uint8_t)~mask;
        }
        return;
    }
    int idx = ep_index_of(d, ep);
    if (idx < 0) {
        dev_add_ep(d, ep);
        idx = ep_index_of(d, ep);
    }
    if (idx < 0 || idx >= APP_ZB_EP_MAX) {
        return;
    }
    uint8_t bit = (uint8_t)(1u << idx);
    d->on_known |= bit;
    if (on) {
        d->on_mask |= bit;
    } else {
        d->on_mask &= (uint8_t)~bit;
    }
}

bool app_zigbee_gw_ep_is_on(uint16_t short_addr, uint8_t ep)
{
    short_addr = nwk_resolve(short_addr);
    const app_zigbee_dev_t *d = dev_find_addr(short_addr);
    if (!d || ep == 0) {
        return false;
    }
    int idx = ep_index_of(d, ep);
    if (idx < 0) {
        return false;
    }
    return (d->on_mask & (uint8_t)(1u << idx)) != 0;
}

bool app_zigbee_gw_ep_on_known(uint16_t short_addr, uint8_t ep)
{
    short_addr = nwk_resolve(short_addr);
    const app_zigbee_dev_t *d = dev_find_addr(short_addr);
    if (!d || ep == 0) {
        return false;
    }
    int idx = ep_index_of(d, ep);
    if (idx < 0) {
        return false;
    }
    return (d->on_known & (uint8_t)(1u << idx)) != 0;
}

bool app_zigbee_gw_any_ep_on(uint16_t short_addr)
{
    short_addr = nwk_resolve(short_addr);
    const app_zigbee_dev_t *d = dev_find_addr(short_addr);
    if (!d) {
        return false;
    }
    return (d->on_mask & d->on_known) != 0;
}

static void emit_report(uint16_t addr, uint8_t ep, app_zb_report_kind_t kind, int32_t value)
{
    if (kind == APP_ZB_REP_ONOFF || kind == APP_ZB_REP_BINARY) {
        app_zigbee_gw_ep_note_onoff(addr, ep, value != 0);
    }
    if (s_report_cb) {
        s_report_cb(addr, ep, kind, value, s_report_user);
    }
}

static esp_err_t sync_frame(uint8_t cmd0, uint8_t cmd1, uint8_t addr_mode, uint16_t nwk,
                            uint8_t ep, const uint8_t *data, size_t data_len, int timeout_ms,
                            app_zb_wait_kind_t wait_kind, uint8_t *out_status, uint8_t *out_payload,
                            size_t out_cap, size_t *out_len);
static esp_err_t ezsp_cmd(uint16_t frame_id, const uint8_t *params, size_t params_len, int wait_ms);
static esp_err_t ezsp_cmd_match(uint16_t frame_id, const uint8_t *params, size_t params_len,
                                uint16_t wait_frame_id, int wait_ms);
static bool ezsp_log_network_info(void);
static esp_err_t ash_soft_resync(void);
static void ezsp_rf_diag_energy_scan(void);
static uint8_t ezsp_pick_quiet_form_channel(void);
static void ezsp_on_zcl_cluster(uint16_t sender, uint8_t src_ep, uint16_t cluster,
                                const uint8_t *msg, size_t msg_len);
static esp_err_t ezsp_read_state_sync(uint16_t short_addr, uint8_t ep, bool encode_onoff,
                                      uint16_t *out_val);
static void ezsp_join_window_summary(void);
static void ezsp_poll_one_callback(void);
static void ezsp_restore_tc_policy_deny(void);
static void ezsp_scan_child_table(void);
static bool ezsp_get_permit_joining(void);
static esp_err_t ezsp_import_well_known_transient_key(uint8_t timeout_s);
static void ezsp_enable_concentrator(void);
static void ezsp_join_keepalive(void);
static void ezsp_join_reopen_permit(uint8_t dur);
static void zb_dev_nvs_save(void);
static void zb_dev_nvs_load(void);
static void zb_dev_mark_seen(uint16_t nwk);
static size_t zb_dev_prune_unreachable(bool include_bound);
static void drain_rx_ms(int ms);
static void zb_dev_note_traffic(uint16_t nwk, uint8_t ep);
static void zb_dev_seed_from_map(void);

static void enqueue_ep_query(uint16_t nwk)
{
    if (nwk == 0) {
        return;
    }
    for (size_t i = 0; i < s_pending_n; i++) {
        if (s_pending_nwk[i] == nwk) {
            return;
        }
    }
    if (s_pending_n < APP_ZB_DEV_MAX) {
        s_pending_nwk[s_pending_n++] = nwk;
    }
}

static void enqueue_ieee_query(uint16_t nwk)
{
    if (nwk == 0) {
        return;
    }
    for (size_t i = 0; i < s_pending_ieee_n; i++) {
        if (s_pending_ieee_nwk[i] == nwk) {
            return;
        }
    }
    if (s_pending_ieee_n < APP_ZB_DEV_MAX) {
        s_pending_ieee_nwk[s_pending_ieee_n++] = nwk;
    }
}

static void enqueue_simple_query(uint16_t nwk, uint8_t ep)
{
    if (nwk == 0 || ep == 0 || ep == APP_ZB_EP_GREEN_POWER) {
        return;
    }
    for (size_t i = 0; i < s_pending_simple_n; i++) {
        if (s_pending_simple_nwk[i] == nwk && s_pending_simple_ep[i] == ep) {
            return;
        }
    }
    if (s_pending_simple_n < APP_ZB_DEV_MAX) {
        s_pending_simple_nwk[s_pending_simple_n] = nwk;
        s_pending_simple_ep[s_pending_simple_n] = ep;
        s_pending_simple_n++;
    }
}

static void enqueue_sensor_act(uint16_t nwk, uint8_t ep, uint8_t kind, uint16_t cluster)
{
    if (nwk == 0 || ep == 0 || s_sensor_act_n >= SENSOR_SETUP_MAX) {
        return;
    }
    for (size_t i = 0; i < s_sensor_act_n; i++) {
        if (s_sensor_acts[i].nwk == nwk && s_sensor_acts[i].ep == ep &&
            s_sensor_acts[i].kind == kind && s_sensor_acts[i].cluster == cluster) {
            return;
        }
    }
    s_sensor_acts[s_sensor_act_n].nwk = nwk;
    s_sensor_acts[s_sensor_act_n].ep = ep;
    s_sensor_acts[s_sensor_act_n].kind = kind;
    s_sensor_acts[s_sensor_act_n].cluster = cluster;
    s_sensor_act_n++;
}

/** After Simple_Desc: queue Bind / Configure Reporting / IAS CIE (知易 §传感器). */
static void enqueue_sensor_setup_from_mask(uint16_t nwk, uint8_t ep, uint16_t mask)
{
    if ((mask & APP_ZB_CL_SENSOR) == 0 && (mask & APP_ZB_CL_POWER) == 0) {
        return;
    }
    static const uint16_t bind_order[] = {ZCL_CLUSTER_TEMP, ZCL_CLUSTER_HUMIDITY,
                                          ZCL_CLUSTER_OCCUPANCY, ZCL_CLUSTER_POWER,
                                          ZCL_CLUSTER_IAS_ZONE};
    static const uint16_t bind_bits[] = {APP_ZB_CL_TEMP, APP_ZB_CL_HUM, APP_ZB_CL_OCC,
                                         APP_ZB_CL_POWER, APP_ZB_CL_IAS};
    for (size_t i = 0; i < sizeof(bind_order) / sizeof(bind_order[0]); i++) {
        if (mask & bind_bits[i]) {
            enqueue_sensor_act(nwk, ep, SENSOR_ACT_BIND, bind_order[i]);
        }
    }
    if (mask & APP_ZB_CL_TEMP) {
        enqueue_sensor_act(nwk, ep, SENSOR_ACT_CFG_RPT, ZCL_CLUSTER_TEMP);
    }
    if (mask & APP_ZB_CL_HUM) {
        enqueue_sensor_act(nwk, ep, SENSOR_ACT_CFG_RPT, ZCL_CLUSTER_HUMIDITY);
    }
    if (mask & APP_ZB_CL_OCC) {
        enqueue_sensor_act(nwk, ep, SENSOR_ACT_CFG_RPT, ZCL_CLUSTER_OCCUPANCY);
    }
    if (mask & APP_ZB_CL_POWER) {
        enqueue_sensor_act(nwk, ep, SENSOR_ACT_CFG_RPT, ZCL_CLUSTER_POWER);
    }
    if (mask & APP_ZB_CL_IAS) {
        enqueue_sensor_act(nwk, ep, SENSOR_ACT_CIE, ZCL_CLUSTER_IAS_ZONE);
    }
    ESP_LOGW(TAG,
             "sensor setup queued NWK=0x%04X ep=%u mask=0x%04X (Bind/Report/CIE within ~60s)", nwk,
             ep, mask);
}

static uint16_t simple_desc_parse_in_clusters(const uint8_t *msg, size_t msg_len)
{
    /* seq st nwk[2] len ep profile[2] devid[2] ver inCount inClusters... */
    if (msg == NULL || msg_len < 12) {
        return 0;
    }
    uint8_t in_count = msg[11];
    size_t off = 12;
    uint16_t mask = 0;
    for (uint8_t i = 0; i < in_count && (off + 1) < msg_len; i++) {
        uint16_t cl = (uint16_t)msg[off] | ((uint16_t)msg[off + 1] << 8);
        off += 2;
        if (cl == ZCL_CLUSTER_TEMP) {
            mask |= APP_ZB_CL_TEMP;
        } else if (cl == ZCL_CLUSTER_HUMIDITY) {
            mask |= APP_ZB_CL_HUM;
        } else if (cl == ZCL_CLUSTER_OCCUPANCY) {
            mask |= APP_ZB_CL_OCC;
        } else if (cl == ZCL_CLUSTER_IAS_ZONE) {
            mask |= APP_ZB_CL_IAS;
        } else if (cl == ZCL_CLUSTER_POWER) {
            mask |= APP_ZB_CL_POWER;
        } else if (cl == ZCL_CLUSTER_ONOFF) {
            mask |= APP_ZB_CL_ONOFF;
        } else if (cl == ZCL_CLUSTER_LEVEL) {
            mask |= APP_ZB_CL_LEVEL;
        } else if (cl == 0x0300u) {
            mask |= APP_ZB_CL_COLOR;
        }
    }
    return mask;
}

static void ensure_coord_eui(void)
{
    if (s_coord_eui_ok || s_proto != APP_ZB_PROTO_ASH_EZSP) {
        return;
    }
    if (ezsp_cmd(EZSP_GET_EUI64, NULL, 0, 1000) == ESP_OK && s_ezsp_last_params_len >= 8) {
        memcpy(s_coord_eui, s_ezsp_last_params, 8);
        s_coord_eui_ok = true;
    }
}

static void log_dev_mac_line(uint16_t nwk, const uint8_t mac[8])
{
    if (mac == NULL) {
        return;
    }
    /* Match 知易工具: 设备：0xF1C6的MAC为：B6 43 CA … */
    ESP_LOGI(TAG,
             "设备：0x%04X 的MAC为：%02X %02X %02X %02X %02X %02X %02X %02X", nwk, mac[0], mac[1],
             mac[2], mac[3], mac[4], mac[5], mac[6], mac[7]);
}

static void handle_join_notify(const app_zb_frame_view_t *v)
{
    /* data: nwk_L nwk_H MAC[8] node_type */
    if (v->data_len < 11) {
        return;
    }
    uint16_t nwk = (uint16_t)v->data[0] | ((uint16_t)v->data[1] << 8);
    const uint8_t *mac = &v->data[2];
    uint8_t ntype = v->data[10];
    ESP_LOGI(TAG, "join 0x%04X type=%u mac=%02X%02X%02X%02X%02X%02X%02X%02X", nwk, ntype, mac[0],
             mac[1], mac[2], mac[3], mac[4], mac[5], mac[6], mac[7]);
    (void)dev_upsert(nwk, 1, ntype, mac);
    /* Tool flow: join → GET_EPS(nwk≠0) → GET_SIMPLE(ep). Brief settle before probe. */
    enqueue_ep_query(nwk);
}

static void handle_eps_resp(const app_zb_frame_view_t *v)
{
    if (v->data_len < 2 || v->data[0] != 0x00) {
        ESP_LOGW(TAG, "eps resp bad status/len nwk=0x%04X dlen=%u", v->nwk_addr,
                 (unsigned)v->data_len);
        return;
    }
    uint8_t n = v->data[1];
    /* Tool may echo 0x0000 in header for some replies; prefer wait-target NWK. */
    uint16_t nwk = v->nwk_addr;
    if (nwk == 0 && s_wait_active && s_wait_nwk != 0) {
        nwk = s_wait_nwk;
    }
    ESP_LOGI(TAG, "端点总数：%u  NWK=0x%04X", n, nwk);
    for (uint8_t i = 0; i < n && (size_t)(2 + i) < v->data_len; i++) {
        uint8_t ep = v->data[2 + i];
        ESP_LOGI(TAG, "端点列表：%02X", ep);
        if (ep == 0 || ep == APP_ZB_EP_GREEN_POWER) {
            continue;
        }
        (void)dev_upsert(nwk, ep, 0, NULL);
        enqueue_simple_query(nwk, ep);
    }
    /* Tool step3: NWK_TO_IEEE 02/06 after EPS */
    enqueue_ieee_query(nwk);
}

static void handle_ieee_resp(const app_zb_frame_view_t *v)
{
    /* REMOTE 02/86: status + IEEE[8] (tool) */
    if (v->data_len < 9 || v->data[0] != 0x00) {
        ESP_LOGW(TAG, "IEEE resp bad nwk=0x%04X dlen=%u", v->nwk_addr, (unsigned)v->data_len);
        return;
    }
    uint16_t nwk = v->nwk_addr;
    if (nwk == 0 && s_wait_active && s_wait_nwk != 0) {
        nwk = s_wait_nwk;
    }
    const uint8_t *mac = &v->data[1];
    (void)dev_upsert(nwk, 1, 0, mac);
    log_dev_mac_line(nwk, mac);
}

static void handle_light_report(const app_zb_frame_view_t *v)
{
    uint8_t base = app_zb_cmd1_base(v->cmd1);
    if (v->data_len < 1) {
        return;
    }
    uint8_t val = v->data[0];
    if (base == APP_ZB_LIGHT_ONOFF_REP || base == APP_ZB_LIGHT_ONOFF_CMD) {
        emit_report(v->nwk_addr, v->endpoint, APP_ZB_REP_ONOFF, val ? 1 : 0);
    }
}

static void maybe_complete_wait(const app_zb_frame_view_t *v)
{
    if (!s_wait_active || s_wait_matched) {
        return;
    }
    if (v->seq != s_wait_seq || v->cmd0 != s_wait_cmd0) {
        return;
    }
    uint8_t base = app_zb_cmd1_base(v->cmd1);
    if (base != s_wait_cmd1_base) {
        return;
    }

    const bool is_local = app_zb_cmd1_is_local(v->cmd1);
    const bool is_remote = app_zb_cmd1_is_remote(v->cmd1);

    if (s_wait_kind == APP_ZB_WAIT_REMOTE) {
        /* Local ACK with error → fail early; success ACK ignored until remote data. */
        if (is_local) {
            uint8_t st = (v->data_len > 0) ? v->data[0] : 0x00;
            if (st != 0x00) {
                s_wait_status = st;
                s_wait_payload_len = 0;
                s_wait_matched = true;
            }
            return;
        }
        if (!is_remote) {
            return;
        }
    } else {
        /* LOCAL: accept |0x40 (or bare cmd). Ignore remote reports for this wait. */
        if (is_remote && !is_local) {
            return;
        }
        if (!is_local && v->cmd1 != s_wait_cmd1_base) {
            return;
        }
    }

    s_wait_status = (v->data_len > 0) ? v->data[0] : 0x00;
    s_wait_payload_len = 0;
    if (v->data_len > 0) {
        size_t n = v->data_len;
        if (n > sizeof(s_wait_payload)) {
            n = sizeof(s_wait_payload);
        }
        memcpy(s_wait_payload, v->data, n);
        s_wait_payload_len = n;
    }
    s_wait_matched = true;
}

static void dispatch_frame(const uint8_t *buf, size_t frame_len)
{
    app_zb_frame_view_t v;
    if (app_zb_frame_parse(buf, frame_len, &v) != ESP_OK) {
        return;
    }
                zb_log_hex("ZB-RX", buf, frame_len);
    ESP_LOGI(TAG, "RX cmd=%02X/%02X nwk=0x%04X ep=%u seq=%u dlen=%u %s%s", v.cmd0, v.cmd1,
             v.nwk_addr, v.endpoint, v.seq, (unsigned)v.data_len,
             app_zb_cmd1_is_local(v.cmd1) ? "LOCAL" : "",
             app_zb_cmd1_is_remote(v.cmd1) ? "REMOTE" : "");

    maybe_complete_wait(&v);

    if (v.cmd0 == APP_ZB_CMD0_SYS) {
        uint8_t base = app_zb_cmd1_base(v.cmd1);
        if (base == APP_ZB_SYS_NET_UP && app_zb_cmd1_is_remote(v.cmd1)) {
            s_net_up = true;
            s_link_ok = true;
            ESP_LOGI(TAG, "coordinator network up");
            app_zigbee_gw_update_hub_health(true, 90, false);
        } else if (base == APP_ZB_SYS_VER &&
                   (app_zb_cmd1_is_local(v.cmd1) || app_zb_cmd1_is_remote(v.cmd1))) {
            if (v.data_len >= 3) {
                ESP_LOGI(TAG, "fw ver hw=%u maj=%u min=%u", v.data[0], v.data[1], v.data[2]);
            }
            s_net_up = true;
            s_link_ok = true;
        }
        return;
    }

    if (v.cmd0 == APP_ZB_CMD0_NWK) {
        uint8_t base = app_zb_cmd1_base(v.cmd1);
        if (base == APP_ZB_NWK_JOIN_INFO && app_zb_cmd1_is_remote(v.cmd1)) {
            handle_join_notify(&v);
            return;
        }
        if (base == APP_ZB_NWK_GET_EPS && app_zb_cmd1_is_remote(v.cmd1)) {
            handle_eps_resp(&v);
            return;
        }
        if (base == APP_ZB_NWK_NWK_TO_IEEE && app_zb_cmd1_is_remote(v.cmd1)) {
            handle_ieee_resp(&v);
            return;
        }
        return;
    }

    if (v.cmd0 == APP_ZB_CMD0_LIGHT && app_zb_cmd1_is_remote(v.cmd1)) {
        handle_light_report(&v);
    }
}

static void feed_rx_bytes(const uint8_t *chunk, int n)
{
    for (int i = 0; i < n; i++) {
        uint8_t c = chunk[i];
        if (s_rx_len == 0) {
            if (c != APP_ZB_FRAME_HDR) {
            continue;
        }
            s_rx_acc[0] = c;
            s_rx_len = 1;
            continue;
        }
        if (s_rx_len >= sizeof(s_rx_acc)) {
            s_rx_len = 0;
            if (c == APP_ZB_FRAME_HDR) {
                s_rx_acc[0] = c;
                s_rx_len = 1;
            }
            continue;
        }
        s_rx_acc[s_rx_len++] = c;
        if (s_rx_len >= 2) {
            uint8_t need = s_rx_acc[1];
            if (need < APP_ZB_FRAME_MIN_LEN || need > APP_ZB_FRAME_MAX_LEN) {
                /* resync */
                s_rx_len = 0;
                if (c == APP_ZB_FRAME_HDR) {
                    s_rx_acc[0] = c;
                    s_rx_len = 1;
                }
                continue;
            }
            if (s_rx_len >= (size_t)need) {
                size_t flen = 0;
                if (app_zb_frame_check(s_rx_acc, s_rx_len, &flen)) {
                    dispatch_frame(s_rx_acc, flen);
        } else {
                    zb_log_hex("ZB-RX-BAD", s_rx_acc, s_rx_len);
                    ESP_LOGW(TAG, "bad XOR, drop frame");
                }
                s_rx_len = 0;
            }
        }
    }
}

static esp_err_t ezsp_send_aps(uint16_t dest, uint16_t profile, uint16_t cluster, uint8_t src_ep,
                               uint8_t dst_ep, const uint8_t *msg, size_t msg_len);

static void process_one_sensor_act(void)
{
    if (s_sensor_act_n == 0 || s_proto != APP_ZB_PROTO_ASH_EZSP) {
        return;
    }
    sensor_act_t act = s_sensor_acts[0];
    memmove(&s_sensor_acts[0], &s_sensor_acts[1], (s_sensor_act_n - 1) * sizeof(s_sensor_acts[0]));
    s_sensor_act_n--;

    app_zigbee_dev_t *d = dev_find_addr(act.nwk);
    if (d == NULL || mac_is_zero(d->mac)) {
        ESP_LOGW(TAG, "sensor act skip NWK=0x%04X — no MAC yet", act.nwk);
        return;
    }
    ensure_coord_eui();
    vTaskDelay(pdMS_TO_TICKS(200));

    if (act.kind == SENSOR_ACT_BIND) {
        if (!s_coord_eui_ok) {
            ESP_LOGW(TAG, "Bind skip — no coordinator EUI");
            return;
        }
        /* ZDO Bind_req: srcEUI8 srcEp cluster2 dstMode=03 dstEUI8 dstEp */
        uint8_t zdo[24];
        size_t i = 0;
        zdo[i++] = s_zdo_seq++;
        memcpy(&zdo[i], d->mac, 8);
        i += 8;
        zdo[i++] = act.ep;
        zdo[i++] = (uint8_t)(act.cluster & 0xFF);
        zdo[i++] = (uint8_t)(act.cluster >> 8);
        zdo[i++] = 0x03; /* IEEE */
        memcpy(&zdo[i], s_coord_eui, 8);
        i += 8;
        zdo[i++] = 0x01; /* coordinator HA EP */
        ESP_LOGI(TAG, "ZB-TX ZDO Bind_req NWK=0x%04X ep=%u cl=0x%04X → coord", act.nwk, act.ep,
                 act.cluster);
        (void)ezsp_send_aps(act.nwk, ZDO_PROFILE_ID, ZDO_BIND_REQ, 0, 0, zdo, i);
        return;
    }

    if (act.kind == SENSOR_ACT_CFG_RPT) {
        /* ZCL Configure Reporting (0x06) — max interval ≥3600 per 知易 */
        uint8_t zcl[16];
        size_t n = 0;
        zcl[n++] = 0x00; /* fc */
        zcl[n++] = s_zcl_seq++;
        zcl[n++] = 0x06; /* Configure Reporting */
        zcl[n++] = 0x00; /* direction: reported */
        zcl[n++] = 0x00; /* attrId lo — MeasuredValue / Occupancy / Batt% */
        zcl[n++] = 0x00; /* attrId hi; Power uses 0x0021 below */
        if (act.cluster == ZCL_CLUSTER_TEMP) {
            zcl[n++] = 0x29; /* int16 */
            zcl[n++] = 30;
            zcl[n++] = 0; /* min 30s */
            zcl[n++] = 0x10;
            zcl[n++] = 0x0E; /* max 3600 */
            zcl[n++] = 10;
            zcl[n++] = 0; /* Δ 0.1°C */
        } else if (act.cluster == ZCL_CLUSTER_HUMIDITY) {
            zcl[n++] = 0x21; /* uint16 */
            zcl[n++] = 30;
            zcl[n++] = 0;
            zcl[n++] = 0x10;
            zcl[n++] = 0x0E;
            zcl[n++] = 100;
            zcl[n++] = 0; /* Δ 1% */
        } else if (act.cluster == ZCL_CLUSTER_OCCUPANCY) {
            zcl[n++] = 0x18; /* map8 */
            zcl[n++] = 1;
            zcl[n++] = 0;
            zcl[n++] = 0x10;
            zcl[n++] = 0x0E;
            zcl[n++] = 1; /* Δ */
        } else if (act.cluster == ZCL_CLUSTER_POWER) {
            zcl[4] = 0x21; /* BatteryPercentageRemaining */
            zcl[5] = 0x00;
            zcl[n++] = 0x20; /* uint8 */
            zcl[n++] = 60;
            zcl[n++] = 0;
            zcl[n++] = 0x10;
            zcl[n++] = 0x0E;
            zcl[n++] = 2; /* Δ 1% (units of 0.5%) */
        } else {
            return;
        }
        ESP_LOGI(TAG, "ZB-TX ZCL ConfigureReporting NWK=0x%04X ep=%u cl=0x%04X", act.nwk, act.ep,
                 act.cluster);
        (void)ezsp_send_aps(act.nwk, HA_PROFILE_ID, act.cluster, 1, act.ep, zcl, n);
        return;
    }

    if (act.kind == SENSOR_ACT_CIE) {
        if (!s_coord_eui_ok) {
            ESP_LOGW(TAG, "CIE write skip — no coordinator EUI");
            return;
        }
        /* Write IAS_CIE_Address (0x0010) type IEEE (0xF0) = coordinator MAC */
        uint8_t zcl[14];
        size_t n = 0;
        zcl[n++] = 0x00;
        zcl[n++] = s_zcl_seq++;
        zcl[n++] = 0x02; /* Write Attributes */
        zcl[n++] = (uint8_t)(ZCL_ATTR_IAS_CIE_ADDR & 0xFF);
        zcl[n++] = (uint8_t)(ZCL_ATTR_IAS_CIE_ADDR >> 8);
        zcl[n++] = 0xF0; /* IEEE address */
        memcpy(&zcl[n], s_coord_eui, 8);
        n += 8;
        ESP_LOGW(TAG, "ZB-TX IAS write CIE NWK=0x%04X ep=%u (must finish while sensor awake)",
                 act.nwk, act.ep);
        (void)ezsp_send_aps(act.nwk, HA_PROFILE_ID, ZCL_CLUSTER_IAS_ZONE, 1, act.ep, zcl, n);
    }
}

static void process_one_pending_query(void)
{
    if (s_wait_active || !s_uart_ok) {
        return;
    }
    if (s_ash_resync_busy || s_ash_nak_seen || !s_net_up) {
        return; /* never ZDO-probe across soft-resync / NAK / net-down */
    }
    if (s_pending_n > 0) {
        uint16_t nwk = s_pending_nwk[0];
        memmove(&s_pending_nwk[0], &s_pending_nwk[1], (s_pending_n - 1) * sizeof(s_pending_nwk[0]));
        s_pending_n--;
        vTaskDelay(pdMS_TO_TICKS(s_proto == APP_ZB_PROTO_ASH_EZSP ? 1000 : 250));
        if (s_ash_resync_busy || !s_net_up) {
            return;
        }
        if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
            uint8_t zdo[3] = {s_zdo_seq++, (uint8_t)(nwk & 0xFF), (uint8_t)(nwk >> 8)};
            ESP_LOGI(TAG, "ZB-TX ZDO Active_EP_req → NWK=0x%04X", nwk);
            (void)ezsp_send_aps(nwk, ZDO_PROFILE_ID, ZDO_ACTIVE_EP_REQ, 0, 0, zdo, sizeof(zdo));
            return;
        }
        uint8_t st = 0xFF;
        esp_err_t err =
            sync_frame(APP_ZB_CMD0_NWK, APP_ZB_NWK_GET_EPS, APP_ZB_ADDR_MODE_NWK, nwk, 0, NULL, 0,
                       2500, APP_ZB_WAIT_REMOTE, &st, NULL, 0, NULL);
        if (err != ESP_OK) {
            ESP_LOGW(TAG, "GET_EPS 0x%04X failed: %s st=%02X", nwk, esp_err_to_name(err), st);
        }
        return;
    }
    if (s_pending_ieee_n > 0) {
        uint16_t nwk = s_pending_ieee_nwk[0];
        memmove(&s_pending_ieee_nwk[0], &s_pending_ieee_nwk[1],
                (s_pending_ieee_n - 1) * sizeof(s_pending_ieee_nwk[0]));
        s_pending_ieee_n--;
        vTaskDelay(pdMS_TO_TICKS(100));
        if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
            /* ZDO IEEE_addr_req: nwk + reqType=0 + startIndex=0 */
            uint8_t zdo[5] = {s_zdo_seq++, (uint8_t)(nwk & 0xFF), (uint8_t)(nwk >> 8), 0x00, 0x00};
            ESP_LOGI(TAG, "ZB-TX ZDO IEEE_addr_req → NWK=0x%04X (≈知易 02/06)", nwk);
            (void)ezsp_send_aps(nwk, ZDO_PROFILE_ID, ZDO_IEEE_ADDR_REQ, 0, 0, zdo, sizeof(zdo));
            return;
        }
        /* 知易 02/06: DATA req_type=0 start_index=0；工具日志 EP=0x01 */
        uint8_t data[2] = {0x00, 0x00};
        uint8_t st = 0xFF;
        uint8_t pl[16];
        size_t pl_n = 0;
        if (sync_frame(APP_ZB_CMD0_NWK, APP_ZB_NWK_NWK_TO_IEEE, APP_ZB_ADDR_MODE_NWK, nwk, 0x01,
                       data, sizeof(data), 2500, APP_ZB_WAIT_REMOTE, &st, pl, sizeof(pl),
                       &pl_n) == ESP_OK &&
            st == 0x00 && pl_n >= 9) {
            (void)dev_upsert(nwk, 1, 0, &pl[1]);
            log_dev_mac_line(nwk, &pl[1]);
        } else {
            ESP_LOGW(TAG, "GET_MAC 0x%04X failed st=%02X plen=%u", nwk, st, (unsigned)pl_n);
            /* Still show MAC from join notify if any */
            app_zigbee_dev_t *d = dev_find_addr(nwk);
            if (d) {
                log_dev_mac_line(nwk, d->mac);
            }
        }
        return;
    }
    if (s_pending_simple_n > 0) {
        uint16_t nwk = s_pending_simple_nwk[0];
        uint8_t ep = s_pending_simple_ep[0];
        memmove(&s_pending_simple_nwk[0], &s_pending_simple_nwk[1],
                (s_pending_simple_n - 1) * sizeof(s_pending_simple_nwk[0]));
        memmove(&s_pending_simple_ep[0], &s_pending_simple_ep[1],
                (s_pending_simple_n - 1) * sizeof(s_pending_simple_ep[0]));
        s_pending_simple_n--;
        if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
            uint8_t zdo[4] = {s_zdo_seq++, (uint8_t)(nwk & 0xFF), (uint8_t)(nwk >> 8), ep};
            ESP_LOGI(TAG, "ZB-TX ZDO Simple_Desc_req → NWK=0x%04X ep=%u (≈知易 02/04)", nwk, ep);
            (void)ezsp_send_aps(nwk, ZDO_PROFILE_ID, ZDO_SIMPLE_DESC_REQ, 0, 0, zdo, sizeof(zdo));
            return;
        }
        uint8_t st = 0xFF;
        uint8_t pl[48];
        size_t pl_n = 0;
        if (sync_frame(APP_ZB_CMD0_NWK, APP_ZB_NWK_GET_SIMPLE, APP_ZB_ADDR_MODE_NWK, nwk, ep, NULL,
                       0, 2500, APP_ZB_WAIT_REMOTE, &st, pl, sizeof(pl), &pl_n) == ESP_OK &&
            st == 0x00 && pl_n >= 5) {
            app_zigbee_dev_t *d = dev_upsert(nwk, ep, 0, NULL);
            if (d) {
                uint16_t profile = (uint16_t)pl[1] | ((uint16_t)pl[2] << 8);
                uint16_t devid = (uint16_t)pl[3] | ((uint16_t)pl[4] << 8);
                if (d->profile_id == 0 || ep == d->endpoint) {
                    d->profile_id = profile;
                    d->device_id = devid;
                    snprintf(d->name, sizeof(d->name), "%04X:%04X", profile, devid);
                }
                ESP_LOGI(TAG, "simple 0x%04X ep=%u/%u profile=0x%04X device=0x%04X", nwk, ep,
                         (unsigned)d->ep_count, profile, devid);
            }
        } else {
            ESP_LOGW(TAG, "GET_SIMPLE 0x%04X ep=%u failed st=%02X plen=%u", nwk, ep, st,
                     (unsigned)pl_n);
        }
        return;
    }
    if (s_sensor_act_n > 0) {
        process_one_sensor_act();
    }
}

static esp_err_t sync_frame(uint8_t cmd0, uint8_t cmd1, uint8_t addr_mode, uint16_t nwk,
                            uint8_t ep, const uint8_t *data, size_t data_len, int timeout_ms,
                            app_zb_wait_kind_t wait_kind, uint8_t *out_status, uint8_t *out_payload,
                            size_t out_cap, size_t *out_len)
{
    if (!s_uart_ok) {
        return ESP_ERR_INVALID_STATE;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(timeout_ms + 300)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    uint8_t seq = next_seq();
    uint8_t tx[ZB_TX_MAX];
    size_t tx_n =
        app_zb_frame_build(tx, sizeof(tx), cmd0, cmd1, addr_mode, nwk, ep, seq, data, data_len);
    if (tx_n == 0) {
        xSemaphoreGive(s_mutex);
        return ESP_ERR_INVALID_SIZE;
    }

    s_wait_active = true;
    s_wait_seq = seq;
    s_wait_cmd0 = cmd0;
    s_wait_cmd1_base = cmd1;
    s_wait_kind = wait_kind;
    s_wait_nwk = nwk;
    s_wait_matched = false;
    s_wait_status = 0xFF;
    s_wait_payload_len = 0;

    zb_log_hex("ZB-TX", tx, tx_n);
    ESP_LOGI(TAG, "TX cmd=%02X/%02X nwk=0x%04X ep=%u seq=%u wait=%s", cmd0, cmd1, nwk, ep, seq,
             wait_kind == APP_ZB_WAIT_REMOTE ? "REMOTE" : "LOCAL");

    (void)uart_write_bytes(ZB_UART_NUM, tx, tx_n);
    (void)uart_wait_tx_idle_polling(ZB_UART_NUM);

    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    esp_err_t err = ESP_ERR_TIMEOUT;
    while (xTaskGetTickCount() < deadline) {
        uint8_t chunk[96];
        int n = uart_read_raw(chunk, sizeof(chunk), 40);
        if (n > 0) {
            feed_rx_bytes(chunk, n);
        }
        if (s_wait_matched) {
            err = ESP_OK;
            break;
        }
    }

    uint8_t got_status = s_wait_status;
    size_t got_plen = s_wait_payload_len;
    if (out_status) {
        *out_status = got_status;
    }
    if (out_payload && out_cap && out_len) {
        size_t n = got_plen;
        if (n > out_cap) {
            n = out_cap;
        }
        if (n > 0) {
            memcpy(out_payload, s_wait_payload, n);
        }
        *out_len = n;
    } else if (out_len) {
        *out_len = 0;
    }

    s_wait_active = false;
    xSemaphoreGive(s_mutex);

    ESP_LOGI(TAG, "TX done %02X/%02X → %s st=%02X plen=%u", cmd0, cmd1,
             err == ESP_OK ? "OK" : esp_err_to_name(err), got_status, (unsigned)got_plen);
    /* SYS version payload is hw/maj/min (no status). Other cmds: first byte = status. */
    const bool has_status = !(cmd0 == APP_ZB_CMD0_SYS && cmd1 == APP_ZB_SYS_VER);
    if (err == ESP_OK && has_status && got_plen > 0 && got_status != 0x00) {
        return ESP_FAIL;
    }
    if (err == ESP_OK) {
        s_link_ok = true;
    }
    return err;
}

static void feed_ash_bytes(const uint8_t *chunk, int n);

static void rx_task(void *arg)
{
    (void)arg;
    uint8_t buf[128];
    for (;;) {
        if (!s_uart_ok) {
            vTaskDelay(pdMS_TO_TICKS(200));
            continue;
        }
        if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            int n = uart_read_raw(buf, sizeof(buf), 30);
            if (n > 0) {
                if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
                    feed_ash_bytes(buf, n);
                } else {
                    feed_ash_bytes(buf, n); /* catch late RSTACK */
                feed_rx_bytes(buf, n);
                }
            }
            xSemaphoreGive(s_mutex);
        }
        if (!s_wait_active &&
            (s_pending_n > 0 || s_pending_ieee_n > 0 || s_pending_simple_n > 0 ||
             s_sensor_act_n > 0)) {
            process_one_pending_query();
        }
        /* UART ASH already pushes async CBs — only pull when NCP set callbackPending. */
        if (s_proto == APP_ZB_PROTO_ASH_EZSP && s_ezsp_cb_pending) {
            s_ezsp_cb_pending = false;
            ezsp_poll_one_callback();
        }
        if (s_tc_policy_restore_pending && s_proto == APP_ZB_PROTO_ASH_EZSP && !s_wait_active) {
            s_tc_policy_restore_pending = false;
            ezsp_restore_tc_policy_deny();
        }
        if (s_force_local_close_pending && s_proto == APP_ZB_PROTO_ASH_EZSP && !s_wait_active) {
            s_force_local_close_pending = false;
            if (s_join_close_done) {
                uint8_t zero[1] = {0};
                s_join_closing = true;
                (void)ezsp_cmd(EZSP_PERMIT_JOINING, zero, 1, 600);
                s_join_closing = false;
            }
        }
        if (s_reopen_permit_pending && s_proto == APP_ZB_PROTO_ASH_EZSP && !s_wait_active) {
            s_reopen_permit_pending = false;
            uint8_t left = (uint8_t)app_zigbee_gw_join_remaining_s();
            if (left >= 5 && !s_join_close_done && !s_join_closing) {
                ESP_LOGW(TAG, "re-open permit after spurious NETWORK_CLOSED (%us left)", left);
                ezsp_join_reopen_permit(left > 254 ? 254 : left);
            }
        }
        if (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick) {
            /* Keep-alive ~30s after first early check; soft-resync after 2 fails. */
            if (s_proto == APP_ZB_PROTO_ASH_EZSP && !s_wait_active &&
                (s_join_hb_tick == 0 || xTaskGetTickCount() >= s_join_hb_tick)) {
                s_join_hb_tick = xTaskGetTickCount() + pdMS_TO_TICKS(30000);
                ezsp_join_keepalive();
            }
        } else if (s_join_until_tick != 0 && xTaskGetTickCount() >= s_join_until_tick) {
            s_join_until_tick = 0;
            s_join_hb_tick = 0;
            s_reopen_permit_pending = false;
            s_tc_policy_restore_pending = false;
            ezsp_restore_tc_policy_deny();
            app_coexist_after_zigbee_join();
            ESP_LOGI(TAG, "join window ended (timer) — Wi-Fi scan may resume");
            ezsp_join_window_summary();
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static esp_err_t ezsp_send_aps(uint16_t dest, uint16_t profile, uint16_t cluster, uint8_t src_ep,
                               uint8_t dst_ep, const uint8_t *msg, size_t msg_len)
{
    if (msg_len > 48) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_ash_resync_busy) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_net_up && s_proto == APP_ZB_PROTO_ASH_EZSP) {
        return ESP_ERR_INVALID_STATE; /* avoid 0x91 NETWORK_DOWN mid-resync */
    }
    uint8_t p[3 + 11 + 1 + 1 + 48];
    size_t i = 0;
    p[i++] = EMBER_OUTGOING_DIRECT;
    p[i++] = (uint8_t)(dest & 0xFF);
    p[i++] = (uint8_t)(dest >> 8);
    p[i++] = (uint8_t)(profile & 0xFF);
    p[i++] = (uint8_t)(profile >> 8);
    p[i++] = (uint8_t)(cluster & 0xFF);
    p[i++] = (uint8_t)(cluster >> 8);
    p[i++] = src_ep;
    p[i++] = dst_ep;
    uint16_t opt = (uint16_t)(EMBER_APS_OPTION_RETRY | EMBER_APS_OPTION_ENABLE_ROUTE_DISCOVERY);
    p[i++] = (uint8_t)(opt & 0xFF);
    p[i++] = (uint8_t)(opt >> 8);
    p[i++] = 0x00;
    p[i++] = 0x00; /* groupId */
    p[i++] = 0x00; /* aps sequence */
    p[i++] = 0x00; /* messageTag */
    p[i++] = (uint8_t)msg_len;
    if (msg_len > 0 && msg != NULL) {
        memcpy(&p[i], msg, msg_len);
        i += msg_len;
    }
    esp_err_t err = ezsp_cmd(EZSP_SEND_UNICAST, p, i, 2500);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        uint8_t st = s_ezsp_last_params[0];
        ESP_LOGI(TAG, "ZB-TX sendUnicast dest=0x%04X cl=0x%04X status=0x%02X", dest, cluster, st);
        if (st == EMBER_MAX_MESSAGE_LIMIT_REACHED) {
            /* NCP TX queue full — brief pause + one retry (scene/multi-EP storms). */
            vTaskDelay(pdMS_TO_TICKS(100));
            err = ezsp_cmd(EZSP_SEND_UNICAST, p, i, 2500);
            if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
                st = s_ezsp_last_params[0];
                ESP_LOGI(TAG, "ZB-TX sendUnicast retry dest=0x%04X cl=0x%04X status=0x%02X", dest,
                         cluster, st);
            }
        }
        return (err == ESP_OK && st == EMBER_SUCCESS) ? ESP_OK : ESP_FAIL;
    }
    return err;
}

static void ezsp_on_active_ep_rsp(uint16_t sender, const uint8_t *msg, size_t msg_len)
{
    /* seq, status, nwk[2], count, eps... */
    if (msg_len < 5) {
        return;
    }
    uint8_t status = msg[1];
    uint16_t nwk = (uint16_t)msg[2] | ((uint16_t)msg[3] << 8);
    if (nwk == 0) {
        nwk = sender;
    }
    uint8_t count = msg[4];
    ESP_LOGI(TAG, "ZB-RX Active_EP_rsp (≈知易 02/83) NWK=0x%04X status=0x%02X", nwk, status);
    ESP_LOGI(TAG, "端点总数：%u", count);
    if (status != EMBER_SUCCESS) {
        return;
    }
    zb_dev_mark_seen(nwk);
    for (uint8_t i = 0; i < count && (size_t)(5 + i) < msg_len; i++) {
        uint8_t ep = msg[5 + i];
        ESP_LOGI(TAG, "端点列表：%02X", ep);
        if (ep == 0 || ep == APP_ZB_EP_GREEN_POWER) {
            continue;
        }
        (void)dev_upsert(nwk, ep, 0, NULL);
        enqueue_simple_query(nwk, ep);
    }
    enqueue_ieee_query(nwk); /* ≈知易 02/06 */
}

static void ezsp_on_ieee_addr_rsp(uint16_t sender, const uint8_t *msg, size_t msg_len)
{
    /* seq, status, ieee[8], nwk[2], ... */
    if (msg_len < 12) {
        return;
    }
    uint8_t status = msg[1];
    const uint8_t *mac = &msg[2];
    uint16_t nwk = (uint16_t)msg[10] | ((uint16_t)msg[11] << 8);
    if (nwk == 0) {
        nwk = sender;
    }
    if (status != EMBER_SUCCESS) {
        ESP_LOGW(TAG, "ZB-RX IEEE_addr_rsp status=0x%02X NWK=0x%04X", status, nwk);
        app_zigbee_dev_t *d = dev_find_addr(nwk);
        if (d) {
            log_dev_mac_line(nwk, d->mac);
        }
        return;
    }
    zb_dev_mark_seen(nwk);
    (void)dev_upsert(nwk, 1, 0, mac);
    log_dev_mac_line(nwk, mac);
}

static void ezsp_on_simple_desc_rsp(uint16_t sender, const uint8_t *msg, size_t msg_len)
{
    /* seq, status, nwk[2], len, ep, profile[2], deviceId[2], ver, inCount, inClusters... */
    if (msg_len < 11) {
        return;
    }
    uint8_t status = msg[1];
    uint16_t nwk = (uint16_t)msg[2] | ((uint16_t)msg[3] << 8);
    if (nwk == 0) {
        nwk = sender;
    }
    uint8_t ep = msg[5];
    uint16_t profile = (uint16_t)msg[6] | ((uint16_t)msg[7] << 8);
    uint16_t devid = (uint16_t)msg[8] | ((uint16_t)msg[9] << 8);
    uint16_t in_mask = simple_desc_parse_in_clusters(msg, msg_len);
    ESP_LOGI(TAG,
             "ZB-RX Simple_Desc NWK=0x%04X ep=%u status=0x%02X profile=0x%04X device=0x%04X "
             "in_cl=0x%04X",
             nwk, ep, status, profile, devid, in_mask);
    if (status != EMBER_SUCCESS || ep == 0) {
        return;
    }
    app_zigbee_dev_t *d = dev_upsert(nwk, ep, 0, NULL);
    if (d) {
        /* Classify from primary EP (or first HA Simple_Desc). Extra EPs stay in eps[]. */
        if (d->profile_id == 0 || ep == d->endpoint) {
            d->profile_id = profile;
            d->device_id = devid;
            snprintf(d->name, sizeof(d->name), "%04X:%04X", profile, devid);
        }
        d->in_cl_mask |= in_mask;
        if (in_mask & APP_ZB_CL_SENSOR) {
            hub_wtype_t wt = HUB_W_ONOFF;
            char zh[16] = {0};
            app_zigbee_classify_ex(profile, devid, d->in_cl_mask, &wt, NULL, zh, sizeof(zh), NULL, 0);
            ESP_LOGI(TAG,
                     "device ready SENSOR NWK=0x%04X ep=%u device=0x%04X → %s (Bind/CIE queued)",
                     nwk, ep, devid, zh[0] ? zh : "sensor");
            enqueue_sensor_setup_from_mask(nwk, ep, d->in_cl_mask);
        } else {
            ESP_LOGI(TAG,
                     "device ready NWK=0x%04X ep=%u/%u profile=0x%04X device=0x%04X → "
                     "ctrl_onoff(0x%04X,0,on/off) /* device-level */",
                     nwk, ep, (unsigned)d->ep_count, profile, devid, nwk);
        }
        zb_dev_nvs_save();
    }
}

static void ezsp_on_incoming_message(const uint8_t *p, size_t n)
{
    /* type + EmberApsFrame(11) + lqi + rssi + sender[2] + bind + addr + len + msg */
    if (p == NULL || n < 19) {
        return;
    }
    uint16_t profile = (uint16_t)p[1] | ((uint16_t)p[2] << 8);
    uint16_t cluster = (uint16_t)p[3] | ((uint16_t)p[4] << 8);
    uint8_t src_ep = p[5];
    uint16_t sender = (uint16_t)p[14] | ((uint16_t)p[15] << 8);
    uint8_t msg_len = p[18];
    if ((size_t)19 + msg_len > n) {
        msg_len = (uint8_t)(n - 19);
    }
    const uint8_t *msg = &p[19];
    ESP_LOGI(TAG, "ZB-RX incoming from=0x%04X profile=0x%04X cl=0x%04X srcEp=%u plen=%u", sender,
             profile, cluster, src_ep, msg_len);

    if (profile == HA_PROFILE_ID && sender != 0) {
        zb_dev_note_traffic(sender, src_ep);
    }

    if (profile == ZDO_PROFILE_ID) {
        if (cluster == ZDO_ACTIVE_EP_RSP) {
            ezsp_on_active_ep_rsp(sender, msg, msg_len);
        } else if (cluster == ZDO_IEEE_ADDR_RSP) {
            ezsp_on_ieee_addr_rsp(sender, msg, msg_len);
        } else if (cluster == ZDO_SIMPLE_DESC_RSP) {
            ezsp_on_simple_desc_rsp(sender, msg, msg_len);
        }
        return;
    }
    if (profile == HA_PROFILE_ID && msg_len >= 3 &&
        (cluster == ZCL_CLUSTER_ONOFF || cluster == ZCL_CLUSTER_LEVEL ||
         cluster == ZCL_CLUSTER_TEMP || cluster == ZCL_CLUSTER_HUMIDITY ||
         cluster == ZCL_CLUSTER_OCCUPANCY || cluster == ZCL_CLUSTER_IAS_ZONE)) {
        ezsp_on_zcl_cluster(sender, src_ep, cluster, msg, msg_len);
    }
}

/** ZCL data size for common ZigBee data types (0 → unsupported). */
static uint8_t zcl_type_size(uint8_t dt)
{
    switch (dt) {
    case 0x10: /* boolean */
    case 0x18: /* bitmap8 */
    case 0x20: /* u8 */
    case 0x28: /* s8 */
    case 0x30: /* enum8 */
        return 1;
    case 0x19: /* bitmap16 */
    case 0x21: /* u16 */
    case 0x29: /* s16 */
    case 0x31: /* enum16 */
        return 2;
    case 0x23: /* u32 */
    case 0x2B: /* s32 */
        return 4;
    default:
        return 0;
    }
}

static void zcl_emit_attr(uint16_t sender, uint8_t src_ep, uint16_t cluster, uint16_t attr,
                          uint8_t dt, uint32_t raw_u, bool is_read)
{
    (void)attr;
    (void)is_read;
    if (cluster == ZCL_CLUSTER_ONOFF) {
        ESP_LOGI(TAG, "ZB-RX ZCL OnOff %s=%u from=0x%04X ep=%u", is_read ? "readRsp" : "report",
                 (unsigned)(raw_u ? 1u : 0u), sender, src_ep);
        if (sender == s_attr_nwk && src_ep == s_attr_ep && cluster == s_attr_cluster) {
            s_attr_val = raw_u ? 1u : 0u;
            s_attr_got = true;
        }
        emit_report(sender, src_ep, APP_ZB_REP_ONOFF, raw_u ? 1 : 0);
        emit_report(sender, src_ep, APP_ZB_REP_BINARY, raw_u ? 1 : 0);
        return;
    }
    if (cluster == ZCL_CLUSTER_LEVEL) {
        uint16_t val = (uint16_t)((raw_u * 100u) / 254u);
        ESP_LOGI(TAG, "ZB-RX ZCL Level %s=%u%% from=0x%04X ep=%u", is_read ? "readRsp" : "report",
                 val, sender, src_ep);
        if (sender == s_attr_nwk && src_ep == s_attr_ep && cluster == s_attr_cluster) {
            s_attr_val = val;
            s_attr_got = true;
        }
        emit_report(sender, src_ep, APP_ZB_REP_LEVEL, (int32_t)val);
        return;
    }
    if (cluster == ZCL_CLUSTER_TEMP) {
        /* MeasuredValue: int16, hundredths of °C */
        int16_t centi = (int16_t)(uint16_t)(raw_u & 0xFFFFu);
        int32_t c = (int32_t)centi / 100;
        ESP_LOGI(TAG, "ZB-RX ZCL Temp %s=%d.%02d°C from=0x%04X ep=%u", is_read ? "readRsp" : "report",
                 (int)c, (centi < 0 ? -centi : centi) % 100, sender, src_ep);
        emit_report(sender, src_ep, APP_ZB_REP_TEMP_C, c);
        return;
    }
    if (cluster == ZCL_CLUSTER_HUMIDITY) {
        /* MeasuredValue: uint16, hundredths of % */
        uint16_t centi = (uint16_t)(raw_u & 0xFFFFu);
        int32_t rh = (int32_t)(centi / 100u);
        if (rh > 100) {
            rh = 100;
        }
        ESP_LOGI(TAG, "ZB-RX ZCL RH %s=%ld%% from=0x%04X ep=%u", is_read ? "readRsp" : "report",
                 (long)rh, sender, src_ep);
        emit_report(sender, src_ep, APP_ZB_REP_RH, rh);
        return;
    }
    if (cluster == ZCL_CLUSTER_OCCUPANCY) {
        bool occ = (raw_u & 0x01u) != 0;
        ESP_LOGI(TAG, "ZB-RX ZCL Occupancy/presence %s=%u from=0x%04X ep=%u",
                 is_read ? "readRsp" : "report", (unsigned)occ, sender, src_ep);
        zb_dev_mark_seen(sender);
        emit_report(sender, src_ep, APP_ZB_REP_BINARY, occ ? 1 : 0);
        return;
    }
    (void)dt;
}

/**
 * OnOff / Level / Temp / Humidity / Occupancy / IAS Zone.
 * Read Attributes Response (0x01), Report Attributes (0x0A), IAS cmds.
 */
static void ezsp_on_zcl_cluster(uint16_t sender, uint8_t src_ep, uint16_t cluster,
                                const uint8_t *msg, size_t msg_len)
{
    uint8_t zcl_cmd = msg[2];
    size_t i = 3;

    if (cluster == ZCL_CLUSTER_IAS_ZONE) {
        /* Zone Status Change Notification (server→client) cmd 0x00 */
        if (zcl_cmd == 0x00 && msg_len >= 5) {
            uint16_t zone_st = (uint16_t)msg[3] | ((uint16_t)msg[4] << 8);
            /* Dual-tech: Alarm1 (PIR) | Alarm2 (often mmWave / 2nd channel). */
            bool alarm = (zone_st & 0x0003u) != 0;
            ESP_LOGI(TAG, "ZB-RX IAS ZoneStatus=0x%04X alarm=%u from=0x%04X ep=%u", zone_st,
                     (unsigned)alarm, sender, src_ep);
            zb_dev_mark_seen(sender);
            emit_report(sender, src_ep, APP_ZB_REP_BINARY, alarm ? 1 : 0);
            return;
        }
        /* Zone Enroll Request cmd 0x01 → reply Enroll Response success */
        if (zcl_cmd == 0x01 && msg_len >= 7) {
            uint16_t ztype = (uint16_t)msg[3] | ((uint16_t)msg[4] << 8);
            ESP_LOGI(TAG, "ZB-RX IAS ZoneEnrollReq type=0x%04X from=0x%04X — reply OK", ztype,
                     sender);
            app_zigbee_dev_t *d = dev_find_addr(sender);
            if (d) {
                d->ias_zone_type = ztype;
                /* PIR / presence zone → motion. Contact zone → 门窗 (never promote to motion). */
                if (ztype == APP_ZB_IAS_ZONE_MOTION || ztype == APP_ZB_IAS_ZONE_PRESENCE) {
                    d->device_id = 0x0107;
                    d->in_cl_mask |= APP_ZB_CL_IAS;
                    snprintf(d->name, sizeof(d->name), "%04X:0107",
                             d->profile_id ? d->profile_id : HA_PROFILE_ID);
                    ESP_LOGI(TAG, "IAS zone type → presence/motion NWK=0x%04X", sender);
                    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
                        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
                            app_zigbee_binding_t *b = app_zigbee_map_get(r, s);
                            if (b && b->enabled && b->short_addr == sender &&
                                b->type == HUB_W_CONTACT) {
                                b->type = HUB_W_MOTION;
                                b->encode = APP_ZB_ENC_SENSOR;
                                b->poll = false;
                                hub_widget_t *w = hub_model_widget_by_slot(r, s);
                                if (w) {
                                    w->type = HUB_W_MOTION;
                                }
                                (void)app_zigbee_map_save();
                            }
                        }
                    }
                } else if (ztype == APP_ZB_IAS_ZONE_CONTACT) {
                    d->device_id = 0x0400;
                    d->in_cl_mask |= APP_ZB_CL_IAS;
                    snprintf(d->name, sizeof(d->name), "%04X:0400",
                             d->profile_id ? d->profile_id : HA_PROFILE_ID);
                    ESP_LOGI(TAG, "IAS zone type → contact NWK=0x%04X", sender);
                    for (int r = 0; r < HUB_ROOM_COUNT; r++) {
                        for (int s = 0; s < HUB_WIDGET_MAX; s++) {
                            app_zigbee_binding_t *b = app_zigbee_map_get(r, s);
                            if (b && b->enabled && b->short_addr == sender &&
                                b->type == HUB_W_MOTION) {
                                b->type = HUB_W_CONTACT;
                                b->encode = APP_ZB_ENC_SENSOR;
                                b->poll = false;
                                hub_widget_t *w = hub_model_widget_by_slot(r, s);
                                if (w) {
                                    w->type = HUB_W_CONTACT;
                                }
                                (void)app_zigbee_map_save();
                            }
                        }
                    }
                }
            }
            uint8_t rsp[5] = {0x19, s_zcl_seq++, 0x00, 0x00, 0x01}; /* fc|seq|cmd|code|zoneId */
            (void)ezsp_send_aps(sender, HA_PROFILE_ID, ZCL_CLUSTER_IAS_ZONE, 1, src_ep, rsp,
                                sizeof(rsp));
            /* Ensure CIE is written (知易: within ~60s of join). */
            enqueue_sensor_act(sender, src_ep, SENSOR_ACT_CIE, ZCL_CLUSTER_IAS_ZONE);
            return;
        }
        return;
    }

    if (zcl_cmd == 0x01) {
        while (i + 3 <= msg_len) {
            uint16_t attr = (uint16_t)msg[i] | ((uint16_t)msg[i + 1] << 8);
            uint8_t status = msg[i + 2];
            i += 3;
            if (status != EMBER_SUCCESS || i >= msg_len) {
                break;
            }
            uint8_t dt = msg[i++];
            uint8_t dsz = zcl_type_size(dt);
            if (dsz == 0 || i + dsz > msg_len) {
                break;
            }
            uint32_t raw = 0;
            for (uint8_t k = 0; k < dsz; k++) {
                raw |= (uint32_t)msg[i + k] << (8 * k);
            }
            i += dsz;
            if (attr != 0x0000) {
            continue;
        }
            zcl_emit_attr(sender, src_ep, cluster, attr, dt, raw, true);
        }
        return;
    }
    if (zcl_cmd == 0x0A) {
        while (i + 3 <= msg_len) {
            uint16_t attr = (uint16_t)msg[i] | ((uint16_t)msg[i + 1] << 8);
            i += 2;
            if (i >= msg_len) {
                break;
            }
            uint8_t dt = msg[i++];
            uint8_t dsz = zcl_type_size(dt);
            if (dsz == 0 || i + dsz > msg_len) {
                break;
            }
            uint32_t raw = 0;
            for (uint8_t k = 0; k < dsz; k++) {
                raw |= (uint32_t)msg[i + k] << (8 * k);
            }
            i += dsz;
            if (attr != 0x0000) {
                continue;
            }
            zcl_emit_attr(sender, src_ep, cluster, attr, dt, raw, false);
        }
    }
}

static void ezsp_on_trust_center_join(const uint8_t *p, size_t n)
{
    /* Silicon trustCenterPostJoinHandler 0x0024:
     * newNodeId[2] eui64[8] status policyDecision parentId[2] */
    if (n < 14) {
        return;
    }
    uint16_t nwk = (uint16_t)p[0] | ((uint16_t)p[1] << 8);
    const uint8_t *eui = &p[2];
    uint8_t status = p[10];
    uint8_t decision = p[11];
    uint16_t parent = (uint16_t)p[12] | ((uint16_t)p[13] << 8);
    if (status == EMBER_DEVICE_LEFT) {
        app_zigbee_dev_t *left = dev_find_addr(nwk);
        if (left == NULL) {
            left = dev_find_mac(eui);
        }
        if (left) {
            left->online = false;
            zb_dev_nvs_save();
        }
        ESP_LOGI(TAG, "ZB-RX device left NWK=0x%04X (keep table row; wait secured rejoin)", nwk);
        return;
    }
    /* DENY/NO_ACTION still notify host with a transient NWK — must NOT MAC-merge
     * or we poison the live short_addr and break control of already-joined devices. */
    if (decision == EMBER_DENY_JOIN || decision == EMBER_NO_ACTION) {
        ESP_LOGI(TAG,
                 "ZB-RX join denied/ignored NWK=0x%04X status=%u decision=%u parent=0x%04X",
                 nwk, status, decision, parent);
        return;
    }
    if (decision != EMBER_USE_PRECONFIGURED_KEY && decision != EMBER_SEND_KEY_IN_THE_CLEAR) {
        ESP_LOGW(TAG, "ZB-RX join unknown decision=%u NWK=0x%04X — ignore", decision, nwk);
        return;
    }

    app_zigbee_dev_t *known = dev_find_mac(eui);
    const bool already = (known != NULL && known->ep_count > 0 && known->profile_id != 0);
    ESP_LOGI(TAG,
             "ZB-RX join trustCenterPostJoinHandler(0x0024) NWK=0x%04X status=%u "
             "decision=%u parent=0x%04X%s",
             nwk, status, decision, parent,
             already ? " — known device, skip rediscovery" : " — next Active_EP/Simple_Desc");
    (void)dev_upsert(nwk, already ? known->endpoint : 1, APP_ZB_NODE_ROUTER, eui);
    zb_dev_mark_seen(nwk);
    log_dev_mac_line(nwk, eui);
    zb_dev_nvs_save();
    if (!already) {
        enqueue_ep_query(nwk);
    } else if (known && (known->in_cl_mask & APP_ZB_CL_SENSOR)) {
        /* Rejoin sleepy sensor: re-Bind/CIE while awake (知易 ~60s window). */
        uint8_t ep = known->endpoint ? known->endpoint : 1;
        enqueue_sensor_setup_from_mask(nwk, ep, known->in_cl_mask);
    }
}

static void ezsp_on_child_join(const uint8_t *p, size_t n)
{
    /* childJoinHandler: eui64[8] nodeId[2] newNode bool nodeType */
    if (n < 12) {
        return;
    }
    const uint8_t *eui = &p[0];
    uint16_t nwk = (uint16_t)p[8] | ((uint16_t)p[9] << 8);
    bool joining = p[10] != 0;
    uint8_t ntype = (n >= 12) ? p[11] : APP_ZB_NODE_END;
    if (nwk == 0 || nwk == 0xFFFE) {
        return;
    }
    if (!joining) {
        app_zigbee_dev_t *left = dev_find_addr(nwk);
        if (left == NULL) {
            left = dev_find_mac(eui);
        }
        if (left) {
            left->online = false;
            zb_dev_nvs_save();
        }
        ESP_LOGI(TAG, "ZB-RX child leave NWK=0x%04X → offline", nwk);
        return;
    }
    ESP_LOGI(TAG, "ZB-RX childJoin NWK=0x%04X type=%u (end-device child of this TC)", nwk, ntype);
    (void)dev_upsert(nwk, 1, ntype, eui);
    zb_dev_mark_seen(nwk);
    log_dev_mac_line(nwk, eui);
    zb_dev_nvs_save();
    enqueue_ep_query(nwk);
}

static void ezsp_dispatch_payload(const uint8_t *data, size_t len)
{
    ezsp_view_t v;
    if (!ezsp_parse(data, len, s_ezsp_ext, &v)) {
        return;
    }
    ESP_LOGI(TAG, "ZB-RX EZSP %s seq=%u id=0x%04X ext=%d plen=%u cb=%d",
             v.is_async_callback ? "CB" : (v.is_response ? "RSP" : "CMD"), v.seq, v.frame_id,
             (int)v.extended, (unsigned)v.params_len, (int)v.callback_pending);

    if (v.callback_pending) {
        s_ezsp_cb_pending = true;
    }

    /* Async CBs reuse the command seq; only latch the matching command RSP.
     * Exception: response to ezspCallback (wait_frame_id=0xFFFF) may be the handler itself. */
    if (v.is_response && v.seq == s_ezsp_wait_seq &&
        (s_ezsp_wait_frame_id == 0xFFFFu ||
         (!v.is_async_callback && v.frame_id == s_ezsp_wait_frame_id))) {
        s_ezsp_got_resp = true;
        s_ezsp_last_frame_id = v.frame_id;
        size_t n = v.params_len;
        if (n > sizeof(s_ezsp_last_params)) {
            n = sizeof(s_ezsp_last_params);
        }
        if (n > 0 && v.params) {
            memcpy(s_ezsp_last_params, v.params, n);
        }
        s_ezsp_last_params_len = n;
    }

    if (v.frame_id == EZSP_VERSION && v.is_response && !v.is_async_callback) {
        s_ash_got_ezsp_ver = true;
        s_link_ok = true;
        size_t n = len;
        if (n > sizeof(s_ezsp_ver_payload)) {
            n = sizeof(s_ezsp_ver_payload);
        }
        memcpy(s_ezsp_ver_payload, data, n);
        s_ezsp_ver_len = n;
        if (v.params_len >= 1) {
            s_ezsp_proto_ver = v.params[0];
            s_ezsp_ext = (s_ezsp_proto_ver >= 8);
            uint8_t stype = v.params_len > 1 ? v.params[1] : 0;
            uint16_t sver = 0;
            if (v.params_len >= 4) {
                sver = (uint16_t)v.params[2] | ((uint16_t)v.params[3] << 8);
            }
            ESP_LOGI(TAG, "EZSP version ok proto=%u stackType=%u stackVer=0x%04X (EmberZNet NCP)",
                     s_ezsp_proto_ver, stype, sver);
        }
    } else if (v.frame_id == EZSP_TRUST_CENTER_JOIN_HANDLER) {
        ezsp_on_trust_center_join(v.params, v.params_len);
    } else if (v.frame_id == EZSP_CHILD_JOIN_HANDLER) {
        ezsp_on_child_join(v.params, v.params_len);
    } else if (v.frame_id == EZSP_INCOMING_MESSAGE_HANDLER) {
        ezsp_on_incoming_message(v.params, v.params_len);
    } else if (v.frame_id == EZSP_STACK_STATUS_HANDLER && v.params_len >= 1) {
        const char *name = "";
        if (v.params[0] == EMBER_NETWORK_UP) {
            name = " NETWORK_UP";
            s_net_up = true;
        } else if (v.params[0] == EMBER_NETWORK_DOWN) {
            name = " NETWORK_DOWN";
            s_net_up = false;
        } else if (v.params[0] == EMBER_NETWORK_OPENED) {
            name = " NETWORK_OPENED";
            /*
             * After intentional close, spurious OPENED → local permit(0).
             * Never force-close while the host join window is still active.
             */
            bool win =
                (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick);
            if (s_join_close_done && !s_join_closing && !win) {
                s_force_local_close_pending = true;
            }
        } else if (v.params[0] == EMBER_NETWORK_CLOSED) {
            name = " NETWORK_CLOSED";
            /*
             * Soft-resync / NCP glitches can assert CLOSED while the host still
             * wants the window open (log: open 120s → CLOSED ~1s later). Re-open
             * for the remaining time instead of ending the window + TC-deny.
             */
            bool win =
                (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick);
            if (win && !s_join_closing && !s_join_close_done) {
                s_reopen_permit_pending = true;
                ESP_LOGW(TAG, "NETWORK_CLOSED while join window open — schedule re-permit");
            } else {
                s_join_until_tick = 0;
                s_join_hb_tick = 0;
                if (!s_join_close_done) {
                    s_tc_policy_restore_pending = true;
                    ezsp_join_window_summary();
                }
                app_coexist_after_zigbee_join();
            }
        }
        ESP_LOGI(TAG, "ZB-RX stackStatus 0x%02X%s", v.params[0], name);
    } else if (v.frame_id == EZSP_ENERGY_SCAN_RESULT_HANDLER && v.params_len >= 2) {
        uint8_t ch = v.params[0];
        int8_t rssi = (int8_t)v.params[1];
        if (ch >= 11 && ch <= 26) {
            s_scan_energy_ch[ch] = rssi;
        }
        /* Typical noise floor ~-90..-80; activity often >-70 */
        if (rssi > -75) {
            s_scan_energy_hits++;
        }
        if (rssi > s_scan_energy_best) {
            s_scan_energy_best = rssi;
            s_scan_energy_best_ch = ch;
        }
        ESP_LOGI(TAG, "ZB-RX energyScan ch=%u rssi=%d dBm", ch, (int)rssi);
    } else if (v.frame_id == EZSP_NETWORK_FOUND_HANDLER && v.params_len >= 14) {
        /* EmberZigbeeNetwork: ch, pan[2], epid[8], allowJoin, stackProfile, nwkUpdateId (+lqi/rssi) */
        uint8_t ch = v.params[0];
        uint16_t pan = (uint16_t)v.params[1] | ((uint16_t)v.params[2] << 8);
        uint8_t allow = v.params[11];
        int8_t rssi = (v.params_len >= 16) ? (int8_t)v.params[15] : 0;
        s_scan_net_hits++;
        if (ch >= 11 && ch <= 26) {
            s_scan_foreign_mask |= (1u << (ch - 11));
        }
        if (allow) {
            s_scan_foreign_open++;
        }
        ESP_LOGI(TAG, "ZB-RX networkFound pan=0x%04X ch=%u allowJoin=%u rssi=%d (foreign net)",
                 pan, ch, allow, (int)rssi);
    } else if (v.frame_id == EZSP_SCAN_COMPLETE_HANDLER) {
        /*
         * EZSP v13 scanCompleteHandler(channel, status) — plen=2. One CB per
         * scanned channel (energy: last one; active: channels w/o found nets).
         */
        uint8_t ch = (v.params_len >= 1) ? v.params[0] : 0;
        uint8_t st = (v.params_len >= 2) ? v.params[1] :
                     ((v.params_len >= 1) ? v.params[0] : 0xFF);
        ESP_LOGI(TAG, "ZB-RX scanComplete ch=%u status=0x%02X energy_hits=%u net_hits=%u best=%d@ch%u",
                 ch, st, s_scan_energy_hits, s_scan_net_hits, (int)s_scan_energy_best,
                 s_scan_energy_best_ch);
        s_scan_done = true;
    }
}

/**
 * Apply peer ackNum without rewinding our send counter.
 * Stale ACK rewind (frm_tx=ack_num blindly) duplicated frmNums and killed the link
 * for the whole join window (log: every networkState times out until ASH RST).
 */
static void ash_note_peer_ack(uint8_t peer_next, bool is_nak)
{
    peer_next = (uint8_t)(peer_next & 7u);
    if (is_nak) {
        /* Adopt only if peer_next is near our counter; blind rewind desyncs worse. */
        uint8_t ahead = (uint8_t)((s_ash_frm_tx - peer_next) & 7u);
        if (ahead <= 2u) {
            s_ash_frm_tx = peer_next;
        }
        s_ash_nak_seen = true;
        ESP_LOGW(TAG, "ASH NAK peer_next=%u frm_tx=%u — pause TX (resync on next timeout)",
                 peer_next, s_ash_frm_tx);
        return;
    }
    if (peer_next == s_ash_frm_tx) {
        return; /* in sync */
    }
    /* How far is our next-TX ahead of what peer expects? 1..4 → we sent more; ignore stale. */
    uint8_t ahead = (uint8_t)((s_ash_frm_tx - peer_next) & 7u);
    if (ahead >= 1u && ahead <= 4u) {
        ESP_LOGD(TAG, "ASH ignore stale ACK peer_next=%u frm_tx=%u", peer_next, s_ash_frm_tx);
        return;
    }
    /* Peer appears ahead of us — rare; adopt to re-align. */
    s_ash_frm_tx = peer_next;
}

static void ash_handle_frame(const app_ash_frame_t *f)
{
    if (f == NULL) {
        return;
    }
    if (f->type == APP_ASH_FT_RSTACK) {
        s_ash_got_rstack = true;
        s_proto = APP_ZB_PROTO_ASH_EZSP;
        ESP_LOGI(TAG, "ASH RSTACK ver=%u reset=%u — EZSP-NCP (EmberZNet)",
                 f->data_len > 0 ? f->data[0] : 0, f->data_len > 1 ? f->data[1] : 0);
        s_ash_frm_tx = 0;
        s_ash_ack_rx = 0;
        s_ezsp_ext = false;
        s_ep_added = false; /* NCP RAM cleared — must re-addEndpoint */
        s_ash_nak_seen = false;
        return;
    }
    if (f->type == APP_ASH_FT_DATA) {
        s_ash_ack_rx = (uint8_t)((f->frm_num + 1) & 7);
        ash_note_peer_ack(f->ack_num, false); /* piggyback ACK */
        uint8_t ack[8];
        size_t an = app_ash_build_ack(ack, sizeof(ack), s_ash_ack_rx, false);
        if (an > 0) {
            (void)uart_write_bytes(ZB_UART_NUM, ack, an);
        }
        ezsp_dispatch_payload(f->data, f->data_len);
        return;
    }
    if (f->type == APP_ASH_FT_ACK || f->type == APP_ASH_FT_NAK) {
        ash_note_peer_ack(f->ack_num, f->type == APP_ASH_FT_NAK);
    }
}

static void feed_ash_bytes(const uint8_t *chunk, int n)
{
    app_ash_frame_t fr;
    for (int i = 0; i < n; i++) {
        if (app_ash_rx_byte(&s_ash_rx, chunk[i], &fr)) {
            ash_handle_frame(&fr);
        }
    }
}

static void drain_rx_ms(int ms)
{
    uint8_t dump[128];
    size_t total = 0;
    TickType_t until = xTaskGetTickCount() + pdMS_TO_TICKS(ms);
    while (xTaskGetTickCount() < until) {
        int n = uart_read_raw(dump, sizeof(dump), 40);
        if (n > 0) {
            total += (size_t)n;
            zb_log_hex("ZB-RX", dump, (size_t)n);
            if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(100)) == pdTRUE) {
                /* Always try ASH parse (RSTACK may arrive before proto known). */
                feed_ash_bytes(dump, n);
                if (s_proto != APP_ZB_PROTO_ASH_EZSP) {
                    feed_rx_bytes(dump, n);
                }
                xSemaphoreGive(s_mutex);
            }
        }
    }
    if (total == 0) {
        /* Short quiet drains (leave-wait loops) are normal — don't spam. */
        if (ms >= 300) {
            ESP_LOGW(TAG, "UART RX silent %d ms (GPIO%d level=%d, idle should be 1)", ms,
                     (int)ZB_RX_GPIO, gpio_get_level(ZB_RX_GPIO));
        }
    } else if (ms >= 300) {
        ESP_LOGI(TAG, "UART RX activity: %u bytes in %d ms", (unsigned)total, ms);
    }
}

static bool s_ash_retry_lock; /**< no resync-retry from inside resync itself */

#define ASH_RESYNC_COOLDOWN_MS 10000

static esp_err_t ash_send_raw_ezsp(const uint8_t *ezsp, size_t ezsp_len, uint16_t wait_frame_id,
                                   int wait_ms)
{
    uint8_t wire[160];
    size_t wn =
        app_ash_build_data(wire, sizeof(wire), s_ash_frm_tx, s_ash_ack_rx, false, ezsp, ezsp_len);
    if (wn == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    zb_log_hex("ZB-TX", wire, wn);
    s_ezsp_wait_seq = ezsp[0];
    s_ezsp_wait_frame_id = wait_frame_id;
    s_ezsp_got_resp = false;
    s_ezsp_last_params_len = 0;
    (void)uart_write_bytes(ZB_UART_NUM, wire, wn);
    (void)uart_wait_tx_idle_polling(ZB_UART_NUM);
    s_ash_frm_tx = (uint8_t)((s_ash_frm_tx + 1) & 7);

    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(wait_ms);
    while (xTaskGetTickCount() < deadline) {
        uint8_t chunk[96];
        int n = uart_read_raw(chunk, sizeof(chunk), 40);
        if (n > 0) {
            feed_ash_bytes(chunk, n);
        }
        if (s_ezsp_got_resp) {
            s_ash_nak_seen = false; /* link answered — clear pause latch */
            /* Drain a short window so NETWORK_UP / OPENED CBs update s_net_up. */
            TickType_t drain_until = xTaskGetTickCount() + pdMS_TO_TICKS(80);
            while (xTaskGetTickCount() < drain_until) {
                n = uart_read_raw(chunk, sizeof(chunk), 20);
                if (n > 0) {
                    feed_ash_bytes(chunk, n);
                } else {
            break;
        }
            }
            return ESP_OK;
        }
    }
    /* Timed out: flush late bytes (NAK/RSP) so frm_tx can resync before next cmd. */
    {
        TickType_t drain_until = xTaskGetTickCount() + pdMS_TO_TICKS(120);
        while (xTaskGetTickCount() < drain_until) {
            uint8_t chunk[96];
            int n = uart_read_raw(chunk, sizeof(chunk), 20);
            if (n > 0) {
                feed_ash_bytes(chunk, n);
            } else {
            break;
        }
        }
    }
    ESP_LOGW(TAG, "EZSP timeout wait id=0x%04X seq=%u", wait_frame_id, s_ezsp_wait_seq);
    return ESP_ERR_TIMEOUT;
}

static esp_err_t ezsp_cmd_match(uint16_t frame_id, const uint8_t *params, size_t params_len,
                                uint16_t wait_frame_id, int wait_ms)
{
    /* Concurrent TX during soft-resync corrupts ASH (log: RST interleaved with ZDO). */
    if (s_ash_resync_busy && !s_ash_retry_lock) {
        return ESP_ERR_INVALID_STATE;
    }
    uint8_t ez[96];
    size_t n;
    uint8_t seq = s_ezsp_seq++;
    if (!s_ezsp_ext && frame_id == EZSP_VERSION) {
        n = ezsp_build_version_legacy(ez, sizeof(ez), seq, params && params_len ? params[0] : 0x0D);
        wait_frame_id = EZSP_VERSION;
    } else {
        n = ezsp_build_cmd(ez, sizeof(ez), seq, frame_id, params, params_len);
    }
    if (n == 0) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_mutex != NULL &&
        xSemaphoreTake(s_mutex, pdMS_TO_TICKS(wait_ms > 0 ? wait_ms + 500 : 1000)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    /* Re-check after lock — resync may have started while we waited. */
    if (s_ash_resync_busy && !s_ash_retry_lock) {
    xSemaphoreGive(s_mutex);
        return ESP_ERR_INVALID_STATE;
    }
    esp_err_t err = ash_send_raw_ezsp(ez, n, wait_frame_id, wait_ms);
    const bool join_open =
        (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick);
    if (err == ESP_ERR_TIMEOUT && !s_ash_retry_lock && wait_frame_id != EZSP_VERSION) {
        if (join_open || s_join_closing) {
            /* Mid-window / soft-close timeouts must not ASH RST (kills 0x0024 CBs). */
            ESP_LOGW(TAG,
                     "ezsp 0x%04X timed out during join%c — skip ASH resync",
                     wait_frame_id, s_join_closing ? 'C' : ' ');
        } else if (s_ash_resync_cooldown_until != 0 &&
                   xTaskGetTickCount() < s_ash_resync_cooldown_until) {
            ESP_LOGW(TAG, "ezsp 0x%04X timed out — resync cooldown, skip", wait_frame_id);
        } else {
            /* bellows-style recovery: idle desync → ASH RST + re-version + resend once.
               Gate ALL other EZSP with s_ash_resync_busy while mutex is released. */
            s_ash_resync_busy = true;
            xSemaphoreGive(s_mutex);
            ESP_LOGW(TAG, "ezsp 0x%04X timed out — ASH resync + retry once", wait_frame_id);
            s_ash_retry_lock = true;
            esp_err_t rerr = ash_soft_resync();
            s_ash_retry_lock = false;
            s_ash_resync_cooldown_until =
                xTaskGetTickCount() + pdMS_TO_TICKS(ASH_RESYNC_COOLDOWN_MS);
            s_ash_resync_busy = false;
            if (s_mutex != NULL &&
                xSemaphoreTake(s_mutex, pdMS_TO_TICKS(wait_ms > 0 ? wait_ms + 500 : 1000)) !=
                    pdTRUE) {
                return ESP_ERR_TIMEOUT;
            }
            /* Only retry management cmds — never re-blast a timed-out ZDO/ZCL unicast. */
            if (rerr == ESP_OK && wait_frame_id != EZSP_SEND_UNICAST) {
                err = ash_send_raw_ezsp(ez, n, wait_frame_id, wait_ms);
            } else if (rerr == ESP_OK) {
                err = ESP_ERR_TIMEOUT; /* caller may retry later when net is stable */
            }
        }
    }
    if (s_mutex != NULL) {
        xSemaphoreGive(s_mutex);
    }
    return err;
}

static esp_err_t ezsp_cmd(uint16_t frame_id, const uint8_t *params, size_t params_len, int wait_ms)
{
    return ezsp_cmd_match(frame_id, params, params_len, frame_id, wait_ms);
}

/** Pull one pending NCP callback (response frame_id is the handler / noCallbacks). */
static void ezsp_poll_one_callback(void)
{
    /* Quiet: do not spam ZB-TX hex for routine callback pulls. */
    uint8_t ez[8];
    uint8_t seq = s_ezsp_seq++;
    size_t n = ezsp_build_cmd(ez, sizeof(ez), seq, EZSP_CALLBACK, NULL, 0);
    if (n == 0 || s_mutex == NULL) {
        return;
    }
    if (xSemaphoreTake(s_mutex, pdMS_TO_TICKS(300)) != pdTRUE) {
        return;
    }
    /* Skip zb_log_hex — use ash path without flooding the console. */
    {
        uint8_t wire[48];
        size_t wn =
            app_ash_build_data(wire, sizeof(wire), s_ash_frm_tx, s_ash_ack_rx, false, ez, n);
        if (wn > 0) {
            s_ezsp_wait_seq = ez[0];
            s_ezsp_wait_frame_id = 0xFFFFu;
            s_ezsp_got_resp = false;
            s_ezsp_last_params_len = 0;
            (void)uart_write_bytes(ZB_UART_NUM, wire, wn);
            (void)uart_wait_tx_idle_polling(ZB_UART_NUM);
            s_ash_frm_tx = (uint8_t)((s_ash_frm_tx + 1) & 7);
            TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(150);
            while (xTaskGetTickCount() < deadline) {
                uint8_t chunk[96];
                int rn = uart_read_raw(chunk, sizeof(chunk), 20);
                if (rn > 0) {
                    feed_ash_bytes(chunk, rn);
                }
                if (s_ezsp_got_resp) {
                    break;
                }
            }
        }
    }
    xSemaphoreGive(s_mutex);
}

static esp_err_t ezsp_set_config(uint8_t id, uint16_t value)
{
    uint8_t p[3] = {id, (uint8_t)(value & 0xFF), (uint8_t)(value >> 8)};
    esp_err_t err = ezsp_cmd(EZSP_SET_CONFIGURATION_VALUE, p, sizeof(p), 1000);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        ESP_LOGD(TAG, "setConfig id=0x%02X val=%u → 0x%02X", id, value, s_ezsp_last_params[0]);
    }
    return err;
}

static esp_err_t ezsp_add_ha_endpoint(void)
{
    /* endpoint, profileId, deviceId, appFlags, inCount, outCount, inClusters[], outClusters[] */
    const uint16_t in_cl[] = {0x0000, 0x0006, ZCL_CLUSTER_IAS_ZONE}; /* basic, onoff, IAS */
    const uint16_t out_cl[] = {0x0006, 0x0008, ZCL_CLUSTER_TEMP, ZCL_CLUSTER_HUMIDITY,
                               ZCL_CLUSTER_OCCUPANCY, ZCL_CLUSTER_IAS_ZONE};
    uint8_t p[8 + 4 * 2];
    size_t i = 0;
    p[i++] = 1; /* endpoint */
    p[i++] = 0x04;
    p[i++] = 0x01; /* profile 0x0104 */
    p[i++] = 0x08;
    p[i++] = 0x00; /* deviceId 0x0008 (range extender / generic) */
    p[i++] = 0x00; /* appFlags / deviceVersion */
    p[i++] = (uint8_t)(sizeof(in_cl) / sizeof(in_cl[0]));
    p[i++] = (uint8_t)(sizeof(out_cl) / sizeof(out_cl[0]));
    for (size_t c = 0; c < sizeof(in_cl) / sizeof(in_cl[0]); c++) {
        p[i++] = (uint8_t)(in_cl[c] & 0xFF);
        p[i++] = (uint8_t)(in_cl[c] >> 8);
    }
    for (size_t c = 0; c < sizeof(out_cl) / sizeof(out_cl[0]); c++) {
        p[i++] = (uint8_t)(out_cl[c] & 0xFF);
        p[i++] = (uint8_t)(out_cl[c] >> 8);
    }
    esp_err_t err = ezsp_cmd(EZSP_ADD_ENDPOINT, p, i, 1500);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        ESP_LOGI(TAG, "addEndpoint status=0x%02X", s_ezsp_last_params[0]);
    }
    return err;
}

static bool zb_nvs_sec_is_classic(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("zb_gw", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    (void)nvs_get_u8(h, "sec_v", &v);
    nvs_close(h);
    return v >= 4; /* v4 = ZigBeeAlliance09 classic (join-friendly) */
}

static void zb_nvs_sec_mark_classic(void)
{
    nvs_handle_t h;
    if (nvs_open("zb_gw", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_u8(h, "sec_v", 4);
    (void)nvs_commit(h);
    nvs_close(h);
}

/** One-shot flag: network (re)formed with bellows DEFAULT_CONFIG (stack profile 2). */
static bool zb_nvs_prof2_done(void)
{
    nvs_handle_t h;
    uint8_t v = 0;
    if (nvs_open("zb_gw", NVS_READONLY, &h) != ESP_OK) {
        return false;
    }
    (void)nvs_get_u8(h, "prof2", &v);
    nvs_close(h);
    return v >= 1;
}

static void zb_nvs_prof2_mark(void)
{
    nvs_handle_t h;
    if (nvs_open("zb_gw", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    (void)nvs_set_u8(h, "prof2", 1);
    (void)nvs_commit(h);
    nvs_close(h);
}

/*
 * Host device table persistence (NCP keeps network keys; commercial gateways also
 * restore the host-side device DB so reboot ≠ factory-reset every bulb).
 */
#define ZB_DEV_NVS_KEY "devs"
#define ZB_DEV_NVS_VER 1

typedef struct __attribute__((packed)) {
    uint8_t ver;
    uint8_t count;
    uint8_t reserved[2];
} zb_dev_nvs_hdr_t;

typedef struct __attribute__((packed)) {
    uint16_t short_addr;
    uint8_t endpoint;
    uint8_t ep_count;
    uint8_t eps[APP_ZB_EP_MAX];
    uint8_t node_type;
    uint8_t mac[8];
    uint16_t profile_id;
    uint16_t device_id;
    char name[APP_ZB_DEV_NAME_MAX];
} zb_dev_nvs_row_t;

static void zb_dev_nvs_save(void)
{
    nvs_handle_t h;
    if (nvs_open("zb_gw", NVS_READWRITE, &h) != ESP_OK) {
        return;
    }
    size_t blob_sz = sizeof(zb_dev_nvs_hdr_t) + s_dev_n * sizeof(zb_dev_nvs_row_t);
    uint8_t *blob = (uint8_t *)calloc(1, blob_sz);
    if (blob == NULL) {
        nvs_close(h);
        return;
    }
    zb_dev_nvs_hdr_t *hdr = (zb_dev_nvs_hdr_t *)blob;
    hdr->ver = ZB_DEV_NVS_VER;
    hdr->count = (uint8_t)s_dev_n;
    zb_dev_nvs_row_t *rows = (zb_dev_nvs_row_t *)(blob + sizeof(zb_dev_nvs_hdr_t));
    for (size_t i = 0; i < s_dev_n; i++) {
        rows[i].short_addr = s_devs[i].short_addr;
        rows[i].endpoint = s_devs[i].endpoint;
        rows[i].ep_count = s_devs[i].ep_count;
        memcpy(rows[i].eps, s_devs[i].eps, APP_ZB_EP_MAX);
        rows[i].node_type = s_devs[i].node_type;
        memcpy(rows[i].mac, s_devs[i].mac, 8);
        rows[i].profile_id = s_devs[i].profile_id;
        rows[i].device_id = s_devs[i].device_id;
        memcpy(rows[i].name, s_devs[i].name, APP_ZB_DEV_NAME_MAX);
    }
    esp_err_t err = nvs_set_blob(h, ZB_DEV_NVS_KEY, blob, blob_sz);
    if (err == ESP_OK) {
        err = nvs_commit(h);
    }
    free(blob);
    nvs_close(h);
    if (err == ESP_OK) {
        ESP_LOGI(TAG, "device table NVS save: %u row(s)", (unsigned)s_dev_n);
    } else {
        ESP_LOGW(TAG, "device table NVS save failed: %s", esp_err_to_name(err));
    }
}

static void zb_dev_nvs_load(void)
{
    nvs_handle_t h;
    if (nvs_open("zb_gw", NVS_READONLY, &h) != ESP_OK) {
        return;
    }
    size_t need = 0;
    esp_err_t err = nvs_get_blob(h, ZB_DEV_NVS_KEY, NULL, &need);
    if (err != ESP_OK || need < sizeof(zb_dev_nvs_hdr_t)) {
        nvs_close(h);
        return;
    }
    uint8_t *blob = (uint8_t *)malloc(need);
    if (blob == NULL) {
        nvs_close(h);
        return;
    }
    err = nvs_get_blob(h, ZB_DEV_NVS_KEY, blob, &need);
    nvs_close(h);
    if (err != ESP_OK) {
        free(blob);
        return;
    }
    zb_dev_nvs_hdr_t *hdr = (zb_dev_nvs_hdr_t *)blob;
    if (hdr->ver != ZB_DEV_NVS_VER || hdr->count > APP_ZB_DEV_MAX) {
        free(blob);
        return;
    }
    size_t expect = sizeof(zb_dev_nvs_hdr_t) + (size_t)hdr->count * sizeof(zb_dev_nvs_row_t);
    if (need < expect) {
        free(blob);
        return;
    }
    const zb_dev_nvs_row_t *rows = (const zb_dev_nvs_row_t *)(blob + sizeof(zb_dev_nvs_hdr_t));
    size_t loaded = 0;
    for (uint8_t i = 0; i < hdr->count; i++) {
        if (rows[i].short_addr == 0) {
            continue;
        }
        app_zigbee_dev_t *d =
            dev_upsert(rows[i].short_addr, rows[i].endpoint ? rows[i].endpoint : 1,
                       rows[i].node_type, rows[i].mac);
        if (d == NULL) {
            continue;
        }
        d->ep_count = 0;
        for (uint8_t e = 0; e < rows[i].ep_count && e < APP_ZB_EP_MAX; e++) {
            if (rows[i].eps[e]) {
                dev_add_ep(d, rows[i].eps[e]);
            }
        }
        if (d->ep_count == 0) {
            dev_add_ep(d, rows[i].endpoint ? rows[i].endpoint : 1);
        }
        d->profile_id = rows[i].profile_id;
        d->device_id = rows[i].device_id;
        if (rows[i].name[0]) {
            memcpy(d->name, rows[i].name, APP_ZB_DEV_NAME_MAX);
            d->name[APP_ZB_DEV_NAME_MAX - 1] = '\0';
        }
        /* Offline until probe/traffic — avoids listing dead NVS ghosts as connected. */
        d->online = false;
        loaded++;
    }
    free(blob);
    ESP_LOGI(TAG, "device table NVS restore: %u row(s) (online=0 until probe/traffic)",
             (unsigned)loaded);
}

static bool dev_is_sleepy_sensor(const app_zigbee_dev_t *d)
{
    if (d == NULL) {
        return false;
    }
    if (d->in_cl_mask & APP_ZB_CL_SENSOR) {
        return true;
    }
    switch (d->device_id) {
    case 0x0400:
    case 0x000D:
    case 0x0107:
    case 0x0302:
    case 0x0402:
    case 0x0303:
        return true;
    default:
        return false;
    }
}

static void zb_dev_mark_seen(uint16_t nwk)
{
    nwk = nwk_resolve(nwk);
    if (nwk == 0) {
        return;
    }
    app_zigbee_dev_t *d = dev_find_addr(nwk);
    if (d) {
        d->online = true;
        d->last_seen_tick = xTaskGetTickCount();
    }
}

/** Sleepy / unbound ghost stale after this quiet window (UI refresh prune). */
#define ZB_SLEEPY_STALE_MS 600000u /* 10 min */

static void zb_dev_remove_nwk(uint16_t nwk)
{
    nwk = nwk_resolve(nwk);
    if (nwk == 0) {
        return;
    }
    for (size_t i = 0; i < s_dev_n; i++) {
        if (s_devs[i].short_addr != nwk) {
            continue;
        }
        ESP_LOGW(TAG, "prune unreachable NWK=0x%04X device=0x%04X MAC=%02X%02X…%02X%02X", nwk,
                 s_devs[i].device_id, s_devs[i].mac[0], s_devs[i].mac[1], s_devs[i].mac[6],
                 s_devs[i].mac[7]);
        app_zigbee_map_clear_addr(nwk);
        s_devs[i] = s_devs[s_dev_n - 1];
        memset(&s_devs[s_dev_n - 1], 0, sizeof(s_devs[0]));
        s_dev_n--;
        return;
    }
}

static bool zb_dev_is_stale(const app_zigbee_dev_t *d, uint32_t now_tick)
{
    if (d == NULL) {
        return true;
    }
    if (d->last_seen_tick == 0) {
        return true; /* never proven live this boot / after NVS restore */
    }
    TickType_t age = now_tick - d->last_seen_tick;
    return age >= pdMS_TO_TICKS(ZB_SLEEPY_STALE_MS);
}

/**
 * Probe mains-powered rows with ZDO IEEE_addr_req; drop ghosts that never answer.
 * Sleepy sensors are not IEEE-probed (battery), but UI refresh still ages them out.
 * include_bound=false (background): skip room-bound — avoids ASH storms.
 * include_bound=true  (UI「刷新列表」): re-prove presence; drop stale ENV/contact ghosts.
 */
static size_t zb_dev_prune_unreachable(bool include_bound)
{
    if (s_dev_n == 0 || s_proto != APP_ZB_PROTO_ASH_EZSP || !s_net_up || s_ash_resync_busy) {
        return 0;
    }

    const uint32_t now_tick = xTaskGetTickCount();

    /*
     * UI refresh: child-table alone ≠ alive (NCP keeps dead end-devices for a long time).
     * Clear online; only mark_seen() from probe/traffic may restore it.
     */
    if (include_bound) {
        for (size_t i = 0; i < s_dev_n; i++) {
            s_devs[i].online = false;
        }
    }

    /* Fast drop: offline unbound — include stale sleepy on UI refresh. */
    size_t quick = 0;
    for (size_t i = 0; i < s_dev_n;) {
        uint16_t nwk = s_devs[i].short_addr;
        if (nwk == 0 || s_devs[i].online) {
            i++;
            continue;
        }
        if (app_zigbee_map_has_addr(nwk)) {
            i++;
            continue;
        }
        if (!include_bound && dev_is_sleepy_sensor(&s_devs[i])) {
            i++;
            continue;
        }
        if (include_bound && dev_is_sleepy_sensor(&s_devs[i]) &&
            !zb_dev_is_stale(&s_devs[i], now_tick)) {
            /* Recent report — keep row offline (hidden from join list) for rejoin. */
            i++;
            continue;
        }
        zb_dev_remove_nwk(nwk);
        quick++;
    }

    uint16_t candidates[APP_ZB_DEV_MAX];
    size_t nc = 0;
    const size_t max_probe = include_bound ? 8u : APP_ZB_DEV_MAX;
    for (size_t i = 0; i < s_dev_n && nc < max_probe; i++) {
        uint16_t nwk = s_devs[i].short_addr;
        if (nwk == 0) {
            continue;
        }
        if (dev_is_sleepy_sensor(&s_devs[i])) {
            continue;
        }
        if (!include_bound && app_zigbee_map_has_addr(nwk)) {
            continue;
        }
        /* Background: only probe offline. UI refresh already cleared online. */
        if (!include_bound && s_devs[i].online) {
            continue;
        }
        candidates[nc++] = nwk;
    }
    if (nc == 0) {
        /* Still age out stale bound sleepy on UI refresh (no mains to probe). */
        size_t sleepy_rm = 0;
        if (include_bound) {
            for (size_t i = 0; i < s_dev_n;) {
                if (s_devs[i].online || !dev_is_sleepy_sensor(&s_devs[i])) {
                    i++;
                    continue;
                }
                if (!zb_dev_is_stale(&s_devs[i], now_tick)) {
                    i++;
                    continue;
                }
                zb_dev_remove_nwk(s_devs[i].short_addr);
                sleepy_rm++;
            }
        }
        size_t total = quick + sleepy_rm;
        if (total > 0) {
            zb_dev_nvs_save();
            ESP_LOGW(TAG, "prune quick-drop %u (+stale sleepy %u) bound=%d, %u remain",
                     (unsigned)quick, (unsigned)sleepy_rm, (int)include_bound,
                     (unsigned)s_dev_n);
            app_zigbee_gw_update_hub_health(s_link_ok, s_link_ok ? 88 : 25, false);
        } else {
            ESP_LOGI(TAG, "prune skip: no mains candidates (%u table, bound=%d)",
                     (unsigned)s_dev_n, (int)include_bound);
        }
        return total;
    }

    if (ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1500) != ESP_OK) {
        ESP_LOGW(TAG, "prune: ASH unhealthy — soft-resync before probe");
        if (ash_soft_resync() != ESP_OK || !s_net_up) {
            return 0;
        }
    }

    /* Probe candidates (already offline when include_bound). */
    if (!include_bound) {
        for (size_t i = 0; i < nc; i++) {
            app_zigbee_dev_t *d = dev_find_addr(candidates[i]);
            if (d) {
                d->online = false;
            }
        }
    }

    ESP_LOGI(TAG, "prune: probing %u candidate(s) bound=%d", (unsigned)nc, (int)include_bound);
    for (size_t i = 0; i < nc; i++) {
        if (s_ash_nak_seen || s_ash_resync_busy || !s_net_up) {
            ESP_LOGW(TAG, "prune abort — ASH stressed after %u probe(s)", (unsigned)i);
            break;
        }
        uint8_t zdo[5] = {s_zdo_seq++, (uint8_t)(candidates[i] & 0xFF),
                          (uint8_t)(candidates[i] >> 8), 0x00, 0x00};
        esp_err_t e =
            ezsp_send_aps(candidates[i], ZDO_PROFILE_ID, ZDO_IEEE_ADDR_REQ, 0, 0, zdo, sizeof(zdo));
        if (e != ESP_OK) {
            ESP_LOGW(TAG, "prune probe 0x%04X send fail — stop", candidates[i]);
            break;
        }
        drain_rx_ms(600);
        vTaskDelay(pdMS_TO_TICKS(120));
    }
    drain_rx_ms(300);

    size_t removed = 0;
    for (size_t i = 0; i < s_dev_n;) {
        uint16_t nwk = s_devs[i].short_addr;
        if (s_devs[i].online) {
            i++;
            continue;
        }
        if (dev_is_sleepy_sensor(&s_devs[i])) {
            if (!include_bound) {
                i++;
                continue;
            }
            /* UI refresh: drop stale ENV/contact (powered-off ghosts). */
            if (!zb_dev_is_stale(&s_devs[i], now_tick)) {
                i++;
                continue;
            }
            zb_dev_remove_nwk(nwk);
            removed++;
            continue;
        }
        if (!include_bound && app_zigbee_map_has_addr(nwk)) {
            i++;
            continue;
        }
        /* Mains: only remove if probed this pass. */
        bool probed = false;
        for (size_t c = 0; c < nc; c++) {
            if (candidates[c] == nwk) {
                probed = true;
                break;
            }
        }
        if (!probed) {
            i++;
            continue;
        }
        zb_dev_remove_nwk(nwk); /* also clears map when bound */
        removed++;
    }
    removed += quick;
    if (removed > 0) {
        zb_dev_nvs_save();
        ESP_LOGW(TAG, "prune done: removed %u unreachable (quick=%u) bound=%d, %u remain",
                 (unsigned)removed, (unsigned)quick, (int)include_bound, (unsigned)s_dev_n);
        app_zigbee_gw_update_hub_health(s_link_ok, s_link_ok ? 88 : 25, false);
    } else {
        ESP_LOGI(TAG, "prune done: no removals (%u online/kept, bound=%d)", (unsigned)s_dev_n,
                 (int)include_bound);
    }
    return removed;
}

static void zb_dev_seed_from_map(void)
{
    size_t n = 0;
    const app_zigbee_binding_t *t = app_zigbee_map_table(&n);
    if (t == NULL || n == 0) {
        return;
    }
    size_t added = 0;
    for (size_t i = 0; i < n; i++) {
        if (!t[i].enabled || t[i].short_addr == 0) {
            continue;
        }
        uint8_t ep = t[i].endpoint ? t[i].endpoint : 1;
        bool is_new = (dev_find_addr(t[i].short_addr) == NULL);
        app_zigbee_dev_t *d = dev_upsert(t[i].short_addr, ep, 0, NULL);
        /* Map seed ≠ live presence — must not list ghosts as online. */
        if (d) {
            d->online = false;
        }
        if (is_new) {
            added++;
        }
    }
    if (added > 0) {
        ESP_LOGI(TAG, "seeded %u device(s) from map bindings (online=0 until traffic)",
                 (unsigned)added);
        zb_dev_nvs_save();
    }
}

/** Rebuild host row from live APS/ZCL so reboot + empty NVS still recovers. */
static void zb_dev_note_traffic(uint16_t nwk, uint8_t ep)
{
    if (nwk == 0 || nwk == 0xFFFE) {
        return;
    }
    bool is_new = (dev_find_addr(nwk) == NULL);
    app_zigbee_dev_t *d = dev_upsert(nwk, ep ? ep : 1, 0, NULL);
    if (d == NULL) {
        return;
    }
    zb_dev_mark_seen(nwk);
    if (is_new || mac_is_zero(d->mac)) {
        enqueue_ieee_query(nwk);
        enqueue_ep_query(nwk);
    }
    if (is_new) {
        ESP_LOGI(TAG, "learned device from live traffic NWK=0x%04X ep=%u", nwk, ep ? ep : 1);
        zb_dev_nvs_save();
    }
}

/*
 * bellows DEFAULT_CONFIG_COMMON — the reference host for this exact official
 * Silabs firmware sets these at startup. Missing STACK_PROFILE=2 (ZigBee 3.0
 * beacon) and KEY_TABLE / TC-address-cache silently blocks many ZB3 joins.
 */
static void ezsp_apply_bellows_configs(void)
{
    (void)ezsp_set_config(EZSP_CONFIG_INDIRECT_TRANSMISSION_TIMEOUT, 7680);
    (void)ezsp_set_config(EZSP_CONFIG_STACK_PROFILE, 2);
    (void)ezsp_set_config(EZSP_CONFIG_SUPPORTED_NETWORKS, 1);
    (void)ezsp_set_config(EZSP_CONFIG_MULTICAST_TABLE_SIZE, 16);
    (void)ezsp_set_config(EZSP_CONFIG_TRUST_CENTER_ADDRESS_CACHE_SIZE, 2);
    (void)ezsp_set_config(EZSP_CONFIG_SECURITY_LEVEL, 5);
    (void)ezsp_set_config(EZSP_CONFIG_ADDRESS_TABLE_SIZE, 16);
    (void)ezsp_set_config(EZSP_CONFIG_KEY_TABLE_SIZE, 4);
    (void)ezsp_set_config(EZSP_CONFIG_MAX_END_DEVICE_CHILDREN, 32);
    (void)ezsp_set_config(EZSP_CONFIG_APPLICATION_ZDO_FLAGS, 0x03); /* recv+handle ZDO */
    (void)ezsp_set_config(EZSP_CONFIG_PACKET_BUFFER_COUNT, 255);   /* must be last */
}

static esp_err_t ezsp_set_security_coordinator(void)
{
    /*
     * Classic TC link key ZigBeeAlliance09 (知易工具/多数国产品入网兼容).
     * Hashed-random TCLK caused silent join failures with many bulbs.
     */
    uint8_t st[43];
    memset(st, 0, sizeof(st));
    uint16_t bm =
        (uint16_t)(EMBER_HAVE_PRECONFIGURED_KEY | EMBER_REQUIRE_ENCRYPTED_KEY |
                   EMBER_TRUST_CENTER_GLOBAL_LINK_KEY | EMBER_HAVE_NETWORK_KEY |
                   EMBER_NO_FRAME_COUNTER_RESET);
    st[0] = (uint8_t)(bm & 0xFF);
    st[1] = (uint8_t)(bm >> 8);
    memcpy(&st[2], k_zba09, 16);
    for (int k = 0; k < 16; k++) {
        st[18 + k] = (uint8_t)(esp_random() & 0xFF);
    }
    st[34] = 0;
    ESP_LOGI(TAG, "security: ZigBeeAlliance09 global TCLK (classic, join-friendly)");
    esp_err_t err = ezsp_cmd(EZSP_SET_INITIAL_SECURITY_STATE, st, sizeof(st), 2000);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        ESP_LOGI(TAG, "setInitialSecurityState status=0x%02X", s_ezsp_last_params[0]);
        return (s_ezsp_last_params[0] == EMBER_SUCCESS) ? ESP_OK : ESP_FAIL;
    }
    return err;
}

static void ezsp_fill_network_params(uint8_t np[EMBER_NETWORK_PARAMETERS_LEN], uint8_t channel)
{
    memset(np, 0, EMBER_NETWORK_PARAMETERS_LEN);
    for (int k = 0; k < 8; k++) {
        np[k] = (uint8_t)(esp_random() & 0xFF);
    }
    /* panId: never 0x0000 / 0xFFFF (reserved / broadcast) */
    uint16_t pan;
    do {
        pan = (uint16_t)(esp_random() & 0xFFFF);
    } while (pan == 0x0000u || pan == 0xFFFFu);
    np[8] = (uint8_t)(pan & 0xFF);
    np[9] = (uint8_t)(pan >> 8);
    np[10] = 20; /* radioTxPower dBm — raise for join range / EMI margin */
    np[11] = channel;
    np[12] = 0; /* USE_MAC_ASSOCIATION */
    /* nwkManagerId[13..14]=0, nwkUpdateId[15]=0 */
    /* channels LE 0x07FFF800 (ch 11–26) at offset 16 */
    np[16] = 0x00;
    np[17] = 0xF8;
    np[18] = 0xFF;
    np[19] = 0x07;
    ESP_LOGI(TAG, "form params pan=0x%04X epid=%02X%02X…%02X%02X", pan, np[0], np[1], np[6], np[7]);
}

static esp_err_t ezsp_form_once(uint8_t channel)
{
    uint8_t np[EMBER_NETWORK_PARAMETERS_LEN];
    ezsp_fill_network_params(np, channel);
    ESP_LOGI(TAG, "formNetwork ch=%u tx=%d params=%uB mask=0x07FFF800", channel, (int8_t)np[10],
             (unsigned)EMBER_NETWORK_PARAMETERS_LEN);
    esp_err_t err = ezsp_cmd(EZSP_FORM_NETWORK, np, EMBER_NETWORK_PARAMETERS_LEN, 5000);
    if (err != ESP_OK) {
        return err;
    }
    uint8_t fst = (s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    ESP_LOGI(TAG, "formNetwork status=0x%02X%s net_up=%d", fst,
             fst == EMBER_INVALID_CALL ? " INVALID_CALL" : "", (int)s_net_up);
    /* SUCCESS, or NETWORK_UP already latched from stackStatus CB. */
    if (fst == EMBER_SUCCESS || s_net_up) {
        s_radio_channel = channel; /* fallback if getNetworkParameters parse lags */
        return ESP_OK;
    }
    return ESP_FAIL;
}

static esp_err_t ezsp_ensure_network(void)
{
    /*
     * Boot: version → config/policy/endpoint → networkInit
     *   joined? → done
     *   else setInitialSecurityState → formNetwork → wait NETWORK_UP
     * Later (permit): networkState==joined → skip form.
     */
    if (s_net_up) {
        if (s_radio_channel == 0) {
            ezsp_log_network_info();
        }
        return ESP_OK;
    }

    ezsp_apply_bellows_configs();

    {
        uint8_t pol[2] = {EZSP_TRUST_CENTER_POLICY,
                          (uint8_t)(EZSP_DECISION_ALLOW_JOINS | EZSP_DECISION_ALLOW_UNSECURED_REJOINS)};
        (void)ezsp_cmd(EZSP_SET_POLICY, pol, sizeof(pol), 1000);
        if (s_ezsp_last_params_len >= 1) {
            ESP_LOGI(TAG, "setPolicy TC status=0x%02X", s_ezsp_last_params[0]);
        }
        uint8_t pol_key[2] = {EZSP_POLICY_TC_KEY_REQUEST, EZSP_DECISION_ALLOW_TC_KEY_REQUESTS};
        (void)ezsp_cmd(EZSP_SET_POLICY, pol_key, sizeof(pol_key), 1000);
    }

    if (!s_ep_added) {
        if (ezsp_add_ha_endpoint() == ESP_OK) {
            s_ep_added = true;
        }
    }

    /* Restore tokens if any; NOT_JOINED (0x93) means form a new net. */
    uint8_t init_bm[2] = {0x00, 0x00};
    esp_err_t err = ezsp_cmd(EZSP_NETWORK_INIT, init_bm, sizeof(init_bm), 3000);
    uint8_t init_st = (err == ESP_OK && s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    ESP_LOGI(TAG, "networkInit status=0x%02X", init_st);
    if (init_st == EMBER_INVALID_CALL) {
        /* Already on-network after a prior form — query state instead of re-form. */
        drain_rx_ms(100);
    } else {
        drain_rx_ms(300);
    }

    err = ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1500);
    uint8_t nst = (err == ESP_OK && s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    ESP_LOGI(TAG, "networkState=%u (2=joined)", nst);
    if (nst == EMBER_JOINED_NETWORK || nst == EMBER_JOINED_NETWORK_NO_PARENT || s_net_up) {
        s_net_up = true;
        ezsp_log_network_info();
        const bool ch_ok =
            (s_radio_channel >= 11 && s_radio_channel <= 26) || (s_radio_channel == 0);
        /* One-shot migrate off hashed-TCLK network so bulbs can join (NVS sec_v>=4). */
        if (ch_ok && zb_nvs_sec_is_classic()) {
            /* Idle: rejoins OK, new joins need permit_join UI. */
            uint8_t pol_idle[2] = {EZSP_TRUST_CENTER_POLICY,
                                   EZSP_DECISION_ALLOW_UNSECURED_REJOINS};
            (void)ezsp_cmd(EZSP_SET_POLICY, pol_idle, sizeof(pol_idle), 800);
            s_tc_policy_idle = EZSP_DECISION_ALLOW_UNSECURED_REJOINS;
            return ESP_OK;
        }
        if (ch_ok && !zb_nvs_sec_is_classic()) {
            ESP_LOGW(TAG,
                     "migrating network → ZigBeeAlliance09 classic security "
                     "(old hashed TCLK blocked many joins); re-pair devices after");
        } else if (s_radio_channel != 0 && !ch_ok) {
            ESP_LOGW(TAG, "restored network on invalid ch=%u — leave and re-form", s_radio_channel);
        }
        s_net_up = false;
        (void)ezsp_cmd(EZSP_LEAVE_NETWORK, NULL, 0, 2000);
        nst = EMBER_NO_NETWORK;
    }

    /* Only leave if stack thinks we are mid-join. */
    if (nst != EMBER_NO_NETWORK) {
        (void)ezsp_cmd(EZSP_LEAVE_NETWORK, NULL, 0, 2000);
    }

    /* After leave, wait NETWORK_DOWN before setInitialSecurityState (else 0x70). */
    for (int t = 0; t < 40 && s_net_up; t++) {
        drain_rx_ms(50);
    }
    if (s_net_up) {
        ESP_LOGW(TAG, "NETWORK_DOWN not seen after leave — delay then try security anyway");
        vTaskDelay(pdMS_TO_TICKS(500));
        s_net_up = false;
    } else {
        vTaskDelay(pdMS_TO_TICKS(100));
    }

    if (ezsp_set_security_coordinator() != ESP_OK) {
        ESP_LOGW(TAG, "security init failed — retry once after settle");
        vTaskDelay(pdMS_TO_TICKS(500));
        if (ezsp_set_security_coordinator() != ESP_OK) {
            return ESP_FAIL;
        }
    }
    vTaskDelay(pdMS_TO_TICKS(50));

    /* Pick quietest among preferred channels (boot is before Wi-Fi init). */
    ezsp_rf_diag_energy_scan();
    uint8_t form_ch = ezsp_pick_quiet_form_channel();
    err = ezsp_form_once(form_ch);
    if (err != ESP_OK && !s_net_up) {
        static const uint8_t fallback[] = {25, 20, 26, 15, 11};
        for (size_t i = 0; i < sizeof(fallback) && err != ESP_OK && !s_net_up; i++) {
            if (fallback[i] == form_ch) {
                continue;
            }
            ESP_LOGW(TAG, "form ch%u failed — retry ch%u", form_ch, fallback[i]);
            (void)ezsp_set_security_coordinator();
            err = ezsp_form_once(fallback[i]);
        }
    }
    if (err != ESP_OK && !s_net_up) {
        return ESP_FAIL;
    }

    for (int t = 0; t < 30 && !s_net_up; t++) {
        drain_rx_ms(200);
    }
    err = ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1500);
    nst = (err == ESP_OK && s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    ESP_LOGI(TAG, "networkState after form=%u net_up=%d", nst, (int)s_net_up);
    if (nst == EMBER_JOINED_NETWORK || nst == EMBER_JOINED_NETWORK_NO_PARENT) {
        s_net_up = true;
    }
    if (s_net_up) {
        ezsp_log_network_info();
        zb_nvs_sec_mark_classic();
        (void)ezsp_cmd(EZSP_CLEAR_KEY_TABLE, NULL, 0, 800);
        ezsp_enable_concentrator();
        {
            int8_t pwr = 20;
            (void)ezsp_cmd(EZSP_SET_RADIO_POWER, (uint8_t *)&pwr, 1, 1000);
            if (s_ezsp_last_params_len >= 1) {
                ESP_LOGI(TAG, "setRadioPower 20 dBm status=0x%02X", s_ezsp_last_params[0]);
            }
        }
        if (ezsp_cmd(EZSP_GET_EUI64, NULL, 0, 1000) == ESP_OK && s_ezsp_last_params_len >= 8) {
            const uint8_t *e = s_ezsp_last_params;
            memcpy(s_coord_eui, e, 8);
            s_coord_eui_ok = true;
            ESP_LOGI(TAG, "coordinator EUI64 %02X%02X%02X%02X%02X%02X%02X%02X", e[7], e[6], e[5],
                     e[4], e[3], e[2], e[1], e[0]);
        }
        if (ezsp_cmd(EZSP_GET_NODE_ID, NULL, 0, 1000) == ESP_OK && s_ezsp_last_params_len >= 2) {
            uint16_t nid =
                (uint16_t)s_ezsp_last_params[0] | ((uint16_t)s_ezsp_last_params[1] << 8);
            ESP_LOGI(TAG, "coordinator NWK=0x%04X (expect 0x0000)", nid);
        }
        ESP_LOGI(TAG, "Zigbee network UP — ready for permit_join / TC joins");
    }
    return s_net_up ? ESP_OK : ESP_ERR_INVALID_STATE;
}

/** Quietest preferred channel; pass 1 excludes foreign-coordinator channels. */
static uint8_t ezsp_pick_quiet_form_channel(void)
{
    static const uint8_t pref[] = {25, 20, 26, 15, 11};
    for (int pass = 0; pass < 2; pass++) {
        uint8_t best = 25;
        int8_t best_e = 127;
        bool any = false;
        for (size_t i = 0; i < sizeof(pref); i++) {
            uint8_t ch = pref[i];
            if (pass == 0 && (s_scan_foreign_mask & (1u << (ch - 11)))) {
                continue; /* foreign coordinator lives here */
            }
            int8_t e = s_scan_energy_ch[ch];
            if (e == (int8_t)0x80) {
                continue;
            }
            if (!any || e < best_e) {
                best_e = e;
                best = ch;
                any = true;
            }
        }
        if (any) {
            ESP_LOGI(TAG, "form channel pick ch=%u energy=%d dBm (pass%d, foreign=0x%05X)", best,
                     (int)best_e, pass, (unsigned)s_scan_foreign_mask);
            return best;
        }
    }
    ESP_LOGI(TAG, "form channel pick ch=25 (no energy samples)");
    return 25;
}

/**
 * ASH RST only — restores framing after idle timeouts without expander nRST.
 * NCP RAM (config/endpoint/net) is cleared; tokens survive. Must re-apply bellows
 * config + endpoint BEFORE networkInit (bare init after RST returned 0x93 and
 * left the coordinator off-network — join/close then looked "broken").
 */
static esp_err_t ash_soft_resync(void)
{
    ESP_LOGW(TAG, "ASH soft resync (UART RST, no HW nRST)");
    const bool owned_busy = !s_ash_resync_busy;
    s_ash_resync_busy = true; /* also covers direct callers (open_uart / prune) */
    uart_flush_input(ZB_UART_NUM);
    app_ash_rx_reset(&s_ash_rx);
    s_ash_got_rstack = false;
    s_ash_got_ezsp_ver = false;
    s_ezsp_ext = false;
    s_ash_frm_tx = 0;
    s_ash_ack_rx = 0;
    s_net_up = false;
    s_ep_added = false;
    s_ash_nak_seen = false;

    uint8_t rst[8];
    size_t rn = app_ash_build_rst(rst, sizeof(rst));
    if (rn > 0) {
        zb_log_hex("ZB-TX", rst, rn);
        (void)uart_write_bytes(ZB_UART_NUM, rst, rn);
        (void)uart_wait_tx_idle_polling(ZB_UART_NUM);
    }
    drain_rx_ms(1200);
    if (!s_ash_got_rstack) {
        if (owned_busy) {
            s_ash_resync_busy = false;
        }
        return ESP_ERR_TIMEOUT;
    }
    uint8_t want = 0x0D;
    esp_err_t err = ezsp_cmd(EZSP_VERSION, &want, 1, 2000);
    if (err != ESP_OK || !s_ash_got_ezsp_ver) {
        ESP_LOGW(TAG, "ASH soft resync version failed: %s", esp_err_to_name(err));
        if (owned_busy) {
            s_ash_resync_busy = false;
        }
        return (err != ESP_OK) ? err : ESP_FAIL;
    }
    s_proto = APP_ZB_PROTO_ASH_EZSP;
    s_ezsp_ext = true;
    s_link_ok = true;

    /* bellows: config + endpoint before networkInit after any NCP reset. */
    ezsp_apply_bellows_configs();
    if (ezsp_add_ha_endpoint() == ESP_OK) {
        s_ep_added = true;
    }
    {
        uint8_t pol[2] = {EZSP_TRUST_CENTER_POLICY, EZSP_DECISION_ALLOW_UNSECURED_REJOINS};
        (void)ezsp_cmd(EZSP_SET_POLICY, pol, sizeof(pol), 800);
    }

    uint8_t init_bm[2] = {0x00, 0x00};
    err = ezsp_cmd(EZSP_NETWORK_INIT, init_bm, sizeof(init_bm), 3000);
    uint8_t init_st = (err == ESP_OK && s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    ESP_LOGI(TAG, "ASH soft resync networkInit status=0x%02X", init_st);
    drain_rx_ms(500);
    if (init_st != EMBER_SUCCESS && init_st != EMBER_INVALID_CALL && !s_net_up) {
        vTaskDelay(pdMS_TO_TICKS(300));
        err = ezsp_cmd(EZSP_NETWORK_INIT, init_bm, sizeof(init_bm), 3000);
        init_st = (err == ESP_OK && s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
        ESP_LOGI(TAG, "ASH soft resync networkInit retry status=0x%02X", init_st);
        drain_rx_ms(400);
    }

    (void)ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1500);
    uint8_t nst = (s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    if (nst == EMBER_JOINED_NETWORK || nst == EMBER_JOINED_NETWORK_NO_PARENT || s_net_up) {
        s_net_up = true;
        ESP_LOGI(TAG, "ASH soft resync: network RESTORED state=%u", nst);
        (void)ezsp_log_network_info();
        s_ash_resync_cooldown_until = xTaskGetTickCount() + pdMS_TO_TICKS(ASH_RESYNC_COOLDOWN_MS);
        if (owned_busy) {
            s_ash_resync_busy = false;
        }
        return ESP_OK;
    }
    ESP_LOGW(TAG, "ASH soft resync: networkState=%u after init — tokens may be empty", nst);
    s_net_up = false;
    s_ash_resync_cooldown_until = xTaskGetTickCount() + pdMS_TO_TICKS(ASH_RESYNC_COOLDOWN_MS);
    if (owned_busy) {
        s_ash_resync_busy = false;
    }
    /* Framing is OK; caller may ensure_network (form only if truly no tokens). */
    return ESP_OK;
}

static bool probe_ash_ezsp(void)
{
    app_ash_rx_reset(&s_ash_rx);
    s_ash_got_rstack = false;
    s_ash_got_ezsp_ver = false;
    s_ezsp_ext = false;
    s_ezsp_proto_ver = 0;
    s_ash_frm_tx = 0;
    s_ash_ack_rx = 0;

    uint8_t rst[8];
    size_t rn = app_ash_build_rst(rst, sizeof(rst));
    if (rn > 0) {
        zb_log_hex("ZB-TX", rst, rn);
        (void)uart_write_bytes(ZB_UART_NUM, rst, rn);
        (void)uart_wait_tx_idle_polling(ZB_UART_NUM);
    }
    drain_rx_ms(1500);
    if (!s_ash_got_rstack) {
        return false;
    }

    /* Legacy version first (required). Ask for proto 13 (7.4.x). */
    uint8_t want = 0x0D;
    esp_err_t err = ezsp_cmd(EZSP_VERSION, &want, 1, 2000);
    if (err != ESP_OK || !s_ash_got_ezsp_ver) {
        ESP_LOGW(TAG, "EZSP version failed: %s", esp_err_to_name(err));
        return false;
    }
    s_proto = APP_ZB_PROTO_ASH_EZSP;
    s_link_ok = true;
    s_ezsp_ext = true; /* subsequent cmds use v8+ framing */

    if (ezsp_ensure_network() != ESP_OK) {
        ESP_LOGW(TAG, "network not up yet — permit_join may form/open later");
    }
    return true;
}

static bool probe_version(void)
{
    uint8_t st = 0xFF;
    uint8_t pl[16];
    size_t pl_n = 0;
    esp_err_t err = sync_frame(APP_ZB_CMD0_SYS, APP_ZB_SYS_VER, APP_ZB_ADDR_MODE_NWK, 0x0000, 0x00,
                               NULL, 0, 1200, APP_ZB_WAIT_LOCAL, &st, pl, sizeof(pl), &pl_n);
    if (err == ESP_OK) {
        s_link_ok = true;
        return true;
    }
    /* Module may have sent unsolicited net-up during wait */
    if (s_net_up) {
        s_link_ok = true;
        return true;
    }
    return false;
}

static esp_err_t recover_module_link(void)
{
    ESP_LOGW(TAG, "recover: boot + detect ASH/EZSP or Zhiyi FE");
    ESP_RETURN_ON_ERROR(board_io_expander_zigbee_boot(true), TAG, "boot");
    uart_flush_input(ZB_UART_NUM);
    app_ash_rx_reset(&s_ash_rx);
    s_ash_got_rstack = false;
    drain_rx_ms(800);
    if (probe_ash_ezsp()) {
        return ESP_OK;
    }
    /* Never FE-probe after RSTACK — desyncs EmberZNet ASH session. */
    if (s_ash_got_rstack || s_proto == APP_ZB_PROTO_ASH_EZSP) {
        if (ash_soft_resync() == ESP_OK) {
            (void)ezsp_ensure_network();
            return ESP_OK;
        }
        (void)board_io_expander_zigbee_power(false);
        vTaskDelay(pdMS_TO_TICKS(200));
        ESP_RETURN_ON_ERROR(board_io_expander_zigbee_boot(true), TAG, "boot2");
        return probe_ash_ezsp() ? ESP_OK : ESP_ERR_TIMEOUT;
    }
    if (probe_version() || s_net_up) {
        s_proto = APP_ZB_PROTO_ZHIYI;
        return ESP_OK;
    }
    (void)board_io_expander_zigbee_power(false);
    vTaskDelay(pdMS_TO_TICKS(200));
    ESP_RETURN_ON_ERROR(board_io_expander_zigbee_boot(true), TAG, "boot2");
    return probe_ash_ezsp() ? ESP_OK : ESP_ERR_TIMEOUT;
}

static esp_err_t bringup(void)
{
    /*
     * 1) HW: mux→Zigbee, RF_PWREN, PA00=1, nRST
     * 2) Detect protocol: ASH RSTACK ⇒ EZSP-NCP; else try Zhiyi FE 01/01
     * PC「知易测试工具」的 0xFE 流程仅适用于知易 Host 固件；本板模组回的是 ASH。
     */
    ESP_RETURN_ON_ERROR(board_io_expander_zigbee_boot(true), TAG, "boot");

    const int baud = CONFIG_APP_ZIGBEE_UART_BAUD;
    ESP_RETURN_ON_ERROR(uart_open(baud), TAG, "uart");
    ESP_LOGI(TAG, "UART0 open TX=GPIO%d RX=GPIO%d @%d", (int)ZB_TX_GPIO, (int)ZB_RX_GPIO, baud);

    app_ash_rx_reset(&s_ash_rx);
    s_proto = APP_ZB_PROTO_UNKNOWN;
    s_ash_got_rstack = false;
    drain_rx_ms(1000);

    if (probe_ash_ezsp()) {
        ESP_LOGW(TAG,
                 "link OK ASH/EZSP @%d — 本模组是 EmberZNet NCP，不是知易FE固件。"
                 "PC知易工具(FE)上的设备不在本网；要同工具行为请刷知易Host固件，"
                 "或关USB棒后出厂复位灯具再对本板开窗",
                 baud);
            s_ready = true;
        s_link_ok = true;
            app_zigbee_gw_update_hub_health(true, 92, false);
            return ESP_OK;
        }

    /* RSTACK seen but version/network raced — never FE-probe on ASH NCP. */
    if (s_ash_got_rstack || s_proto == APP_ZB_PROTO_ASH_EZSP) {
        ESP_LOGW(TAG, "ASH detected but probe incomplete — soft resync (skip Zhiyi FE)");
        if (ash_soft_resync() == ESP_OK) {
            (void)ezsp_ensure_network();
            s_ready = true;
            s_link_ok = true;
            app_zigbee_gw_update_hub_health(true, 90, false);
            return ESP_OK;
        }
        if (recover_module_link() == ESP_OK) {
            ESP_LOGI(TAG, "link OK after recover proto=%d", (int)s_proto);
    s_ready = true;
            s_link_ok = true;
            app_zigbee_gw_update_hub_health(true, 92, false);
            return ESP_OK;
        }
        s_ready = true;
        s_link_ok = false;
        app_zigbee_gw_update_hub_health(false, 20, false);
    return ESP_OK;
    }

    if (probe_version() || s_net_up) {
        s_proto = APP_ZB_PROTO_ZHIYI;
        ESP_LOGI(TAG, "Zhiyi FE proto OK @%d", baud);
        s_ready = true;
        s_link_ok = true;
        app_zigbee_gw_update_hub_health(true, 92, false);
        return ESP_OK;
    }

    if (recover_module_link() == ESP_OK) {
        ESP_LOGI(TAG, "link OK after recover proto=%d", (int)s_proto);
        s_ready = true;
        s_link_ok = true;
        app_zigbee_gw_update_hub_health(true, 92, false);
        return ESP_OK;
    }

    s_ready = true;
    s_link_ok = false;
    ESP_LOGW(TAG, "no ASH RSTACK / Zhiyi FE @%d — check wiring/power", baud);
    app_zigbee_gw_update_hub_health(false, 15, false);
    return ESP_OK;
}

/** @return true if caller must run bringup; false if already ready. */
static bool bringup_begin(void)
{
    for (;;) {
        bool mine = false;
        portENTER_CRITICAL(&s_bringup_spin);
        if (s_ready && s_rx_task != NULL) {
            portEXIT_CRITICAL(&s_bringup_spin);
            return false;
        }
        if (!s_bringup_busy) {
            s_bringup_busy = true;
            mine = true;
        }
        portEXIT_CRITICAL(&s_bringup_spin);
        if (mine) {
            return true;
        }
        vTaskDelay(pdMS_TO_TICKS(40));
    }
}

static void bringup_end(void)
{
    portENTER_CRITICAL(&s_bringup_spin);
    s_bringup_busy = false;
    portEXIT_CRITICAL(&s_bringup_spin);
}

esp_err_t app_zigbee_gw_start(void)
{
    if (!bringup_begin()) {
        return ESP_OK;
    }
    if (s_mutex == NULL) {
        s_mutex = xSemaphoreCreateMutex();
        if (s_mutex == NULL) {
            bringup_end();
            return ESP_ERR_NO_MEM;
        }
    }
    esp_err_t err = bringup();
    if (err != ESP_OK) {
        bringup_end();
        return err;
    }
    if (s_rx_task == NULL) {
        BaseType_t ok = xTaskCreate(rx_task, "zb_gw_rx", 4096, NULL, 4, &s_rx_task);
        if (ok != pdPASS) {
            s_rx_task = NULL;
            bringup_end();
            return ESP_ERR_NO_MEM;
        }
    }
    /* Restore host device DB (NCP already holds network keys after reboot). */
    zb_dev_nvs_load();
    zb_dev_seed_from_map();
    bringup_end();
    return ESP_OK;
}

bool app_zigbee_gw_is_ready(void)
{
    return s_ready && s_uart_ok;
}

bool app_zigbee_gw_link_ok(void)
{
    return s_link_ok;
}

void app_zigbee_gw_set_report_cb(app_zigbee_report_cb_t cb, void *user)
{
    s_report_cb = cb;
    s_report_user = user;
}

static void coexist_release_if_idle_join(void)
{
    /* Do not resume Wi-Fi if a prior successful join window is still open. */
    if (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick) {
        return;
    }
    s_join_until_tick = 0;
    app_coexist_after_zigbee_join();
}

/**
 * EZSP v13 / Zigbee2MQTT ember + bellows pre_permit:
 *   importTransientKey(BLANK 00… + FF wildcard, ZigBeeAlliance09).
 * z2m uses 00…00; bellows uses FF…FF — import both for official NCP firmware.
 */
static esp_err_t ezsp_import_one_transient(const uint8_t eui[8], const char *tag)
{
    uint8_t p[8 + 16 + 1];
    memcpy(p, eui, 8);
    memcpy(&p[8], k_zba09, 16);
    p[24] = EZSP_SEC_MAN_FLAGS_NONE;
    esp_err_t err = ezsp_cmd(EZSP_IMPORT_TRANSIENT_KEY, p, sizeof(p), 2000);
    uint8_t st = (err == ESP_OK && s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
    ESP_LOGI(TAG, "importTransientKey %s ZBA09 status=0x%02X plen=%u", tag, st,
             (unsigned)s_ezsp_last_params_len);
    if (err != ESP_OK) {
        return err;
    }
    return (st == EMBER_SUCCESS || st == 0x00) ? ESP_OK : ESP_FAIL;
}

static esp_err_t ezsp_import_well_known_transient_key(uint8_t timeout_s)
{
    if (timeout_s < 60) {
        timeout_s = 60;
    }
    (void)ezsp_set_config(EZSP_CONFIG_TRANSIENT_KEY_TIMEOUT_S, timeout_s);
    (void)ezsp_cmd(EZSP_CLEAR_TRANSIENT_LINK_KEYS, NULL, 0, 1000);

    uint8_t blank[8];
    uint8_t wild[8];
    memset(blank, 0x00, 8); /* z2m ember BLANK_EUI64 */
    memset(wild, 0xFF, 8);  /* bellows wildcard */
    esp_err_t e0 = ezsp_import_one_transient(blank, "EUI=00..00");
    esp_err_t e1 = ezsp_import_one_transient(wild, "EUI=FF..FF");
    if (e0 != ESP_OK && e1 != ESP_OK) {
        ESP_LOGW(TAG, "importTransientKey both failed — ZB3 devices may not join");
        return e0;
    }
    return ESP_OK;
}

/** Optional: getPermitJoining — unused on this NCP (0x011F times out; see log 14:49). */
static bool __attribute__((unused)) ezsp_get_permit_joining(void)
{
    if (ezsp_cmd(EZSP_GET_PERMIT_JOINING, NULL, 0, 500) != ESP_OK ||
        s_ezsp_last_params_len < 1) {
        return false;
    }
    return s_ezsp_last_params[0] != 0;
}

/** HA/z2m: enable high-RAM concentrator after form (many-to-one routes). */
static void ezsp_enable_concentrator(void)
{
    uint8_t p[1 + 2 + 2 + 2 + 1 + 1 + 1];
    size_t i = 0;
    p[i++] = 1; /* on */
    p[i++] = (uint8_t)(EZSP_CONCENTRATOR_HIGH_RAM & 0xFF);
    p[i++] = (uint8_t)(EZSP_CONCENTRATOR_HIGH_RAM >> 8);
    p[i++] = 60; /* minTime s LE */
    p[i++] = 0;
    p[i++] = (uint8_t)(3600 & 0xFF); /* maxTime */
    p[i++] = (uint8_t)(3600 >> 8);
    p[i++] = 3; /* routeErrorThreshold */
    p[i++] = 1; /* deliveryFailureThreshold */
    p[i++] = 0; /* maxHops = stack default */
    if (ezsp_cmd(EZSP_SET_CONCENTRATOR, p, i, 1000) == ESP_OK &&
        s_ezsp_last_params_len >= 1) {
        ESP_LOGI(TAG, "setConcentrator status=0x%02X (z2m/HA parity)", s_ezsp_last_params[0]);
    }
}

static esp_err_t ezsp_broadcast_permit_zdo_to(uint16_t dest, uint8_t seconds)
{
    uint8_t zdo[3] = {s_zdo_seq++, seconds, 0x01}; /* duration, TC significance */
    uint8_t p[2 + 11 + 1 + 1 + sizeof(zdo)];
    size_t i = 0;
    p[i++] = (uint8_t)(dest & 0xFF);
    p[i++] = (uint8_t)(dest >> 8);
    p[i++] = (uint8_t)(ZDO_PROFILE_ID & 0xFF);
    p[i++] = (uint8_t)(ZDO_PROFILE_ID >> 8);
    p[i++] = (uint8_t)(ZDO_MGMT_PERMIT_JOINING_REQ & 0xFF);
    p[i++] = (uint8_t)(ZDO_MGMT_PERMIT_JOINING_REQ >> 8);
    p[i++] = 0;
    p[i++] = 0;
    p[i++] = 0x00;
    p[i++] = 0x00;
    p[i++] = 0x00;
    p[i++] = 0x00;
    p[i++] = 0x00;
    p[i++] = 3;
    p[i++] = (uint8_t)sizeof(zdo);
    memcpy(&p[i], zdo, sizeof(zdo));
    i += sizeof(zdo);
    ESP_LOGI(TAG, "ZB-TX ZDO Mgmt_Permit_Joining → 0x%04X dur=%u", dest, seconds);
    esp_err_t err = ezsp_cmd(EZSP_SEND_BROADCAST, p, i, 2000);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        ESP_LOGI(TAG, "sendBroadcast status=0x%02X", s_ezsp_last_params[0]);
    }
    return err;
}

static esp_err_t ezsp_broadcast_permit_zdo(uint8_t seconds)
{
    /*
     * Only 0xFFFC. A second broadcast to 0xFFFF was timing out on this NCP and
     * desyncing ASH for the rest of the join window (join CBs never arrive).
     * Local permitJoining already opens the coordinator association window.
     */
    return ezsp_broadcast_permit_zdo_to(ZB_NWK_BROADCAST_ROUTERS, seconds);
}

/** After a timed-out EZSP cmd, poke networkState to resync ASH before relying on CBs. */
static void ezsp_ash_nudge(void)
{
    drain_rx_ms(80);
    (void)ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1200);
}

/** After network is confirmed up: transient keys + policy + permitJoining. */
static void ezsp_join_reopen_permit(uint8_t dur)
{
    (void)ezsp_import_well_known_transient_key((uint8_t)(dur + 30));
    uint8_t pol[2] = {EZSP_TRUST_CENTER_POLICY,
                      (uint8_t)(EZSP_DECISION_ALLOW_JOINS | EZSP_DECISION_ALLOW_UNSECURED_REJOINS)};
    (void)ezsp_cmd(EZSP_SET_POLICY, pol, sizeof(pol), 1000);
    uint8_t pol_key[2] = {EZSP_POLICY_TC_KEY_REQUEST, EZSP_DECISION_ALLOW_TC_KEY_REQUESTS};
    (void)ezsp_cmd(EZSP_SET_POLICY, pol_key, sizeof(pol_key), 800);
    uint8_t d[1] = {dur};
    if (ezsp_cmd(EZSP_PERMIT_JOINING, d, 1, 2000) == ESP_OK) {
        ESP_LOGI(TAG, "Step1 re-permitJoining %u s (network must be up)", dur);
        (void)ezsp_broadcast_permit_zdo(dur);
    }
}

/**
 * During join: probe networkState.
 * - OK → reset fail counter
 * - 1st timeout → nudge only
 * - 2nd consecutive timeout → soft-resync + config/networkInit + re-permit
 *   (AGENTS: soft-resync only after repeated timeouts; otherwise whole window
 *   stays deaf — log: 120s of 0x0018 timeouts → 0x0024 never delivered)
 */
static void ezsp_join_keepalive(void)
{
    uint8_t left = app_zigbee_gw_join_remaining_s();
    ESP_LOGI(TAG, "Step1 listen: wait 0x0024 ~%us left ch=%u", left, s_radio_channel);

    esp_err_t err = ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 2000);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        s_join_ash_fails = 0;
        uint8_t st = s_ezsp_last_params[0];
        if (st == EMBER_JOINED_NETWORK || st == EMBER_JOINED_NETWORK_NO_PARENT) {
            ESP_LOGI(TAG, "Step1 ASH ok networkState=%u (joined)", st);
            s_net_up = true;
            return;
        }
        ESP_LOGW(TAG, "Step1 networkState=%u NOT joined — re-permit without ASH RST", st);
        if (left >= 8) {
            ezsp_join_reopen_permit((left > 254) ? 254 : left);
        }
        return;
    }

    s_join_ash_fails++;
    if (s_join_ash_fails < 2 && !s_ash_nak_seen) {
        ESP_LOGW(TAG, "Step1 ASH timeout (%u) — nudge (no RST) %us left", s_join_ash_fails, left);
        ezsp_ash_nudge();
        return;
    }

    s_join_ash_fails = 0;
    s_ash_nak_seen = false;
    if (left < 20) {
        ESP_LOGW(TAG, "Step1 ASH dead, <20s left — skip RST (window ending)");
        return;
    }
    ESP_LOGW(TAG, "Step1 ASH dead during join — soft-resync + restore + re-permit %us", left);
    if (ash_soft_resync() != ESP_OK) {
        ESP_LOGW(TAG, "Step1 recover resync failed");
        return;
    }
    if (!s_net_up) {
        ESP_LOGW(TAG, "Step1 after resync still no network — ensure_network");
        if (ezsp_ensure_network() != ESP_OK) {
            return;
        }
    }
    ezsp_join_reopen_permit((left > 254) ? 254 : left);
}

/**
 * z2m ember close: nudge ASH first (log 14:58: close cmds timed out after 120s silence),
 * then permitJoining(0) + clearTransient + ALLOW_REJOINS_ONLY.
 *
 * Idempotent: NETWORK_CLOSED used to set restore_pending every time, and
 * Mgmt_Permit_Joining(dur=0) re-OPENED the NCP → endless OPENED/CLOSED storm that
 * starved ZCL unicast (OnOff read timeouts / delayed control).
 */
static void ezsp_restore_tc_policy_deny(void)
{
    if (s_join_close_done) {
        return;
    }
    s_join_close_done = true;
    s_tc_policy_restore_pending = false;

    /* Prefer nudge; RST only if ASH is dead — and always restore network after RST. */
    if (ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1500) != ESP_OK) {
        ESP_LOGW(TAG, "close: networkState fail — nudge then soft resync if needed");
        ezsp_ash_nudge();
        if (ezsp_cmd(EZSP_NETWORK_STATE, NULL, 0, 1500) != ESP_OK) {
            ESP_LOGW(TAG, "close: ASH still dead — soft resync + restore net");
            (void)ash_soft_resync();
            if (!s_net_up) {
                (void)ezsp_ensure_network();
            }
        }
    }
    s_reopen_permit_pending = false;
    s_join_closing = true;
    uint8_t zero[1] = {0};
    (void)ezsp_cmd(EZSP_PERMIT_JOINING, zero, 1, 800);
    /*
     * Do NOT broadcast ZDO Mgmt_Permit_Joining(0) here — on this Ember NCP that
     * broadcast briefly asserts NETWORK_OPENED and re-enters the close path.
     * Router windows expire with the original open duration; TC is closed locally.
     */
    (void)ezsp_cmd(EZSP_CLEAR_TRANSIENT_LINK_KEYS, NULL, 0, 800);
    /*
     * Idle TC: allow unsecured rejoins (power-cycle / leave→rejoin) without opening
     * a new-join window. Policy 0 was denying those and forcing factory-reset.
     * New devices still need permit_join (ALLOW_JOINS).
     */
    uint8_t pol[2] = {EZSP_TRUST_CENTER_POLICY, EZSP_DECISION_ALLOW_UNSECURED_REJOINS};
    (void)ezsp_cmd(EZSP_SET_POLICY, pol, sizeof(pol), 800);
    s_tc_policy_idle = EZSP_DECISION_ALLOW_UNSECURED_REJOINS;
    s_join_closing = false;
    ESP_LOGI(TAG,
             "join closed: permit=0 + TC ALLOW_UNSECURED_REJOINS (no new joins; no ZDO close)");
}

/** Window closed (CB or timer): report how many devices joined; refresh UI. */
static void ezsp_join_window_summary(void)
{
    s_join_nag_logged = false;
    size_t joined = (s_dev_n > s_join_start_dev_n) ? (s_dev_n - s_join_start_dev_n) : 0;
    if (joined == 0) {
        ESP_LOGW(TAG,
                 "join window ended: 0 devices — 灯具未发起入网。"
                 "确认: 知易USB棒已关 → 灯具出厂复位 → 30s内贴面板再开窗");
    } else {
        ESP_LOGI(TAG, "join window ended: %u device(s) joined during window", (unsigned)joined);
    }
    app_zigbee_gw_update_hub_health(s_link_ok, s_link_ok ? 88 : 25, false);
}

/** Pump UART/ASH while a scan runs until scanComplete or timeout. */
static void ezsp_scan_wait_done(uint32_t timeout_ms)
{
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(timeout_ms);
    while (!s_scan_done && xTaskGetTickCount() < deadline) {
        uint8_t chunk[96];
        if (s_mutex && xSemaphoreTake(s_mutex, pdMS_TO_TICKS(50)) == pdTRUE) {
            int n = uart_read_raw(chunk, sizeof(chunk), 40);
            if (n > 0) {
                feed_ash_bytes(chunk, n);
            }
            xSemaphoreGive(s_mutex);
        }
        if (s_ezsp_cb_pending) {
            s_ezsp_cb_pending = false;
            ezsp_poll_one_callback();
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

/**
 * Energy scan ch11–26 — proves NCP RF RX path independently of joins.
 * Keep 知易 USB 棒开机靠近面板：若 energy_hits/net_hits>0 → 天线/射频大致正常；
 * 若全程极安静且棒在旁狂发 → 怀疑模组天线/RF 硬件。
 * Then try ACTIVE scan: a joined coordinator usually rejects it (INVALID_CALL),
 * but when allowed it reveals FOREIGN coordinators (知易棒 still ON) that bulbs
 * would join instead of us.
 */
static void ezsp_rf_diag_energy_scan(void)
{
    s_scan_done = false;
    s_scan_energy_hits = 0;
    s_scan_net_hits = 0;
    s_scan_foreign_open = 0;
    s_scan_foreign_mask = 0;
    s_scan_energy_best = -127;
    s_scan_energy_best_ch = 0;
    memset(s_scan_energy_ch, 0x80, sizeof(s_scan_energy_ch)); /* -128 = no sample */

    uint8_t p[6];
    p[0] = EZSP_SCAN_TYPE_ENERGY;
    p[1] = 0x00; /* channelMask LE 0x07FFF800 */
    p[2] = 0xF8;
    p[3] = 0xFF;
    p[4] = 0x07;
    p[5] = 3; /* duration */
    ESP_LOGI(TAG, "RF diag: energy scan ch11-26 (Wi-Fi off) — leave Zhiyi stick ON nearby to test RX");
    esp_err_t err = ezsp_cmd(EZSP_START_SCAN, p, sizeof(p), 2000);
    if (err != ESP_OK || (s_ezsp_last_params_len >= 1 && s_ezsp_last_params[0] != EMBER_SUCCESS)) {
        uint8_t st = (s_ezsp_last_params_len >= 1) ? s_ezsp_last_params[0] : 0xFF;
        ESP_LOGW(TAG, "energy startScan failed err=%s st=0x%02X — skip RF diag",
                 esp_err_to_name(err), st);
        return;
    }
    ezsp_scan_wait_done(8000);
    if (!s_scan_done) {
        ESP_LOGW(TAG, "RF diag: scan timeout (no scanComplete)");
    }
    if (s_scan_energy_hits == 0 && s_scan_net_hits == 0) {
        ESP_LOGW(TAG,
                 "RF diag: NO strong 2.4G energy / no foreign beacons — "
                 "if Zhiyi stick was ON <1m away, check module antenna / RF path");
    } else {
        ESP_LOGI(TAG,
                 "RF diag: RX OK-ish energy_hits=%u net_hits=%u best=%d dBm @ch%u — "
                 "antenna likely fine; joins need factory-reset onto THIS pan",
                 s_scan_energy_hits, s_scan_net_hits, (int)s_scan_energy_best,
                 s_scan_energy_best_ch);
    }

    /* Foreign-coordinator hunt (active scan). Joined NCP normally rejects → info only. */
    s_scan_done = false;
    s_scan_net_hits = 0;
    s_scan_foreign_open = 0;
    p[0] = EZSP_SCAN_TYPE_ACTIVE;
    p[5] = 2;
    ESP_LOGI(TAG, "RF diag: active scan (detect 知易棒/other coordinators still ON)");
    err = ezsp_cmd(EZSP_START_SCAN, p, sizeof(p), 2000);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1 &&
        s_ezsp_last_params[0] == EMBER_SUCCESS) {
        ezsp_scan_wait_done(8000);
        if (s_scan_net_hits > 0) {
            ESP_LOGW(TAG,
                     "RF diag: %u foreign network(s) heard, %u open for join — "
                     "关掉知易USB棒/其它协调器再试，否则灯会加入它们的网",
                     s_scan_net_hits, s_scan_foreign_open);
        } else {
            ESP_LOGI(TAG, "RF diag: no foreign coordinator beacons heard");
        }
    } else {
        ESP_LOGI(TAG, "RF diag: active scan rejected while on-network (0x70 normal) — skipped");
    }
}

/** True when an active scan heard a foreign coordinator on our current channel. */
static bool __attribute__((unused)) ezsp_foreign_on_our_channel(void)
{
    return s_radio_channel >= 11 && s_radio_channel <= 26 &&
           (s_scan_foreign_mask & (1u << (s_radio_channel - 11))) != 0;
}

/** leave + re-apply configs/security + form on `ch`. Caller ensures 0 devices. */
static esp_err_t ezsp_reform_network(uint8_t ch)
{
    ESP_LOGW(TAG, "reform: leave ch=%u → re-form ch=%u", s_radio_channel, ch);
    (void)ezsp_cmd(EZSP_LEAVE_NETWORK, NULL, 0, 2000);
    for (int t = 0; t < 40 && s_net_up; t++) {
        uint8_t chunk[64];
        int n = uart_read_raw(chunk, sizeof(chunk), 40);
        if (n > 0) {
            feed_ash_bytes(chunk, n);
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    s_net_up = false;
    vTaskDelay(pdMS_TO_TICKS(100));
    /* Off-network now: config values (stack profile!) are accepted. */
    ezsp_apply_bellows_configs();
    if (ezsp_set_security_coordinator() != ESP_OK) {
        return ESP_FAIL;
    }
    if (ezsp_form_once(ch) != ESP_OK) {
        return ESP_FAIL;
    }
    zb_nvs_sec_mark_classic();
    (void)ezsp_cmd(EZSP_CLEAR_KEY_TABLE, NULL, 0, 800); /* z2m formNetwork path */
    ezsp_enable_concentrator();
    (void)ezsp_log_network_info();
    ESP_LOGI(TAG, "reformed: now ch=%u (fresh net; 0 devices were lost)", s_radio_channel);
    return ESP_OK;
}

/** 0 devices → free to move: leave + re-form on quietest non-foreign channel. */
static esp_err_t __attribute__((unused)) ezsp_migrate_channel(void)
{
    uint8_t ch = ezsp_pick_quiet_form_channel();
    if (ch == s_radio_channel) {
        ESP_LOGW(TAG, "migrate: no better channel than ch=%u — stay", s_radio_channel);
        return ESP_ERR_INVALID_STATE;
    }
    return ezsp_reform_network(ch);
}

/**
 * Silicon Labs public EZSP Step-1 (Host↔NCP over UART0/ASH — not I2C):
 *   docs.silabs.com sisdk-ezsp: permitJoining 0x0022 + trustCenterPostJoinHandler 0x0024
 *   bellows pre_permit: importTransientKey(FF..FF, ZigBeeAlliance09)
 *                       + setPolicy(ALLOW_JOINS|ALLOW_UNSECURED_REJOINS)
 *                       → permitJoining(duration) → wait 0x0024 → getChildData / Active_EP
 */
static esp_err_t ezsp_permit_join(uint8_t seconds)
{
    if (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick) {
        if (!s_join_nag_logged) {
            s_join_nag_logged = true;
            ESP_LOGI(TAG,
                     "join window still open (~%u s left) — re-clicks ignored (no UART)",
                     app_zigbee_gw_join_remaining_s());
        }
        return ESP_OK; /* do not touch ASH — re-click was killing the link */
    }

    ESP_LOGI(TAG,
             "Step1 Silicon EZSP: UART0 ASH (Zigbee≠I2C/GT911) → open net → "
             "wait trustCenterPostJoinHandler(0x0024)");

    /* Stop ESP32 Wi-Fi radio — same 2.4GHz band EMI as Zigbee NCP RF. */
    app_coexist_before_zigbee_join();
    vTaskDelay(pdMS_TO_TICKS(150));

    if (ezsp_ensure_network() != ESP_OK) {
        ESP_LOGW(TAG, "permit_join: network not up");
        coexist_release_if_idle_join();
        return ESP_ERR_INVALID_STATE;
    }

    /* Drop unbound mains ghosts before opening — clean list for new joins. */
    (void)zb_dev_prune_unreachable(false);
    if (s_radio_channel == 0 || s_radio_channel < 11 || s_radio_channel > 26) {
        ezsp_log_network_info();
    } else {
        ESP_LOGI(TAG, "permit_join using cached ch=%u (skip nwkParams)", s_radio_channel);
    }
    if (s_radio_channel != 0 && (s_radio_channel < 11 || s_radio_channel > 26)) {
        ESP_LOGW(TAG, "permit_join aborted: invalid RF channel %u", s_radio_channel);
        coexist_release_if_idle_join();
        return ESP_ERR_INVALID_STATE;
    }

    /*
     * One-shot STACK_PROFILE=2 reform only when host has never marked prof2 AND
     * the table is empty. Never leave a live joined net just because RAM/NVS table
     * looks empty — that wiped already-paired bulbs and forced factory-reset.
     */
    if (s_dev_n == 0 && !zb_nvs_prof2_done()) {
        uint8_t ch = (s_radio_channel >= 11 && s_radio_channel <= 26) ? s_radio_channel : 25;
        if (ch >= 11 && ch <= 22) {
            ch = 25; /* prefer away from Wi-Fi 1–11 when reforming once */
        }
        ESP_LOGW(TAG, "one-shot re-form → ch=%u (STACK_PROFILE=2; empty host table)", ch);
        if (ezsp_reform_network(ch) == ESP_OK) {
            zb_nvs_prof2_mark();
        } else {
            ESP_LOGW(TAG, "re-form failed — opening on ch=%u anyway", s_radio_channel);
        }
    } else if (s_dev_n == 0 && s_net_up) {
        ESP_LOGI(TAG,
                 "empty host table on live net ch=%u — keep NCP network (restore/learn devices)",
                 s_radio_channel);
    }
    ESP_LOGI(TAG,
             "Step1: skip active-scan-while-joined — 关知易棒; 开关/灯出厂复位后贴面板");

    {
        int8_t pwr = 20;
        (void)ezsp_cmd(EZSP_SET_RADIO_POWER, (uint8_t *)&pwr, 1, 1000);
    }

    /*
     * bellows EZSPv8+ pre_permit (exact bitmask — no SEND_KEY_IN_CLEAR):
     *   1) importTransientKey(EUI=FF..FF, ZigBeeAlliance09)
     *   2) setPolicy(TC, ALLOW_JOINS | ALLOW_UNSECURED_REJOINS)
     *   3) permitJoining + ZDO Mgmt_Permit_Joining
     *   4) on close → restore TC policy (ezsp_restore_tc_policy_deny)
     */
    s_tc_policy_idle = EZSP_DECISION_ALLOW_UNSECURED_REJOINS;
    s_join_close_done = false; /* arm a fresh one-shot close for this window */
    s_tc_policy_restore_pending = false;
    s_force_local_close_pending = false;
    s_reopen_permit_pending = false;
    if (ezsp_import_well_known_transient_key(seconds + 30) != ESP_OK) {
        ESP_LOGW(TAG, "continuing permit_join without confirmed transient key");
    }
    {
        uint8_t pol[2] = {
            EZSP_TRUST_CENTER_POLICY,
            (uint8_t)(EZSP_DECISION_ALLOW_JOINS | EZSP_DECISION_ALLOW_UNSECURED_REJOINS)};
        (void)ezsp_cmd(EZSP_SET_POLICY, pol, sizeof(pol), 1000);
        uint8_t pol_key[2] = {EZSP_POLICY_TC_KEY_REQUEST, EZSP_DECISION_ALLOW_TC_KEY_REQUESTS};
        (void)ezsp_cmd(EZSP_SET_POLICY, pol_key, sizeof(pol_key), 1000);
        uint8_t pol_wk[2] = {EZSP_POLICY_TC_REJOINS_USING_WELL_KNOWN_KEY,
                             EZSP_DECISION_ALLOW_TC_REJOINS_USING_WELL_KNOWN_KEY};
        (void)ezsp_cmd(EZSP_SET_POLICY, pol_wk, sizeof(pol_wk), 1000);
    }
    uint8_t dur[1] = {seconds};
    ESP_LOGI(TAG,
             "EZSP permitJoining(0x0022) %u s ch=%u — Silicon/bellows: ZBA09 + ALLOW_JOINS",
             (unsigned)seconds, s_radio_channel);
    esp_err_t err = ezsp_cmd(EZSP_PERMIT_JOINING, dur, 1, 2500);
    if (err == ESP_OK && s_ezsp_last_params_len >= 1) {
        uint8_t st = s_ezsp_last_params[0];
        ESP_LOGI(TAG, "permitJoining status=0x%02X", st);
        if (st == EMBER_SUCCESS) {
            if (ezsp_broadcast_permit_zdo(seconds) != ESP_OK) {
                ESP_LOGW(TAG, "ZDO permit broadcast timeout — nudging ASH (local window still open)");
                ezsp_ash_nudge();
            }
            s_join_until_tick =
                xTaskGetTickCount() + pdMS_TO_TICKS((uint32_t)seconds * 1000u + 500u);
            s_join_start_dev_n = s_dev_n;
            s_join_nag_logged = false;
            s_join_ash_fails = 0;
            /* Early ASH check (~8s): catch desync from permit broadcast before mid-window deafness. */
            s_join_hb_tick = xTaskGetTickCount() + pdMS_TO_TICKS(8000);
            /* Do NOT call getPermitJoining here — times out on this NCP and desyncs ASH. */
            ESP_LOGW(TAG, "=== Step1 join window %us ch=%u — wait 0x0024 ===",
                     (unsigned)seconds, s_radio_channel);
            ESP_LOGW(TAG,
                     "关知易USB棒 → 开关/灯 出厂复位 → 贴面板(<1m); "
                     "成功日志: ZB-RX join trustCenterPostJoinHandler "
                     "(Router不进child表，勿看 childCount)");
            return ESP_OK;
        }
        coexist_release_if_idle_join();
        return ESP_FAIL;
    }
    coexist_release_if_idle_join();
    return err;
}

static esp_err_t ezsp_ctrl_onoff(uint16_t short_addr, uint8_t ep, bool on)
{
    if (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick) {
        ESP_LOGW(TAG, "OnOff during join window — may starve sensor Bind/CIE / cause ASH timeout");
    }
    /* ZCL cluster-specific: frame control | seq | On(0x01)/Off(0x00) */
    uint8_t zcl[3] = {0x01, s_zcl_seq++, on ? 0x01u : 0x00u};
    ESP_LOGI(TAG, "ZB-TX OnOff NWK=0x%04X ep=%u %s", short_addr, ep, on ? "ON" : "OFF");
    return ezsp_send_aps(short_addr, HA_PROFILE_ID, ZCL_CLUSTER_ONOFF, 1, ep, zcl, sizeof(zcl));
}

static esp_err_t ezsp_ctrl_toggle(uint16_t short_addr, uint8_t ep)
{
    /* ZCL OnOff cluster cmd 0x02 Toggle — device keeps its own state. */
    uint8_t zcl[3] = {0x01, s_zcl_seq++, 0x02u};
    ESP_LOGI(TAG, "ZB-TX OnOff Toggle NWK=0x%04X ep=%u", short_addr, ep);
    return ezsp_send_aps(short_addr, HA_PROFILE_ID, ZCL_CLUSTER_ONOFF, 1, ep, zcl, sizeof(zcl));
}

static esp_err_t ezsp_ctrl_level(uint16_t short_addr, uint8_t ep, uint8_t level_0_100)
{
    /* ZCL Level(0x0008) cmd 0x04 Move to Level (with OnOff), level 0..254, 400ms ramp. */
    uint8_t lv = (uint8_t)((level_0_100 * 254u) / 100u);
    if (lv > 254) {
        lv = 254;
    }
    uint8_t zcl[6] = {0x01, s_zcl_seq++, 0x04u, lv, 0x04, 0x00};
    ESP_LOGI(TAG, "ZB-TX Level NWK=0x%04X ep=%u %u%% (lv=%u)", short_addr, ep,
             (unsigned)level_0_100, lv);
    return ezsp_send_aps(short_addr, HA_PROFILE_ID, 0x0008, 1, ep, zcl, sizeof(zcl));
}

/** ZCL Color Control(0x0300) Move to Hue and Saturation (0x06). hue/sat 0..254. */
static esp_err_t ezsp_ctrl_color_hs(uint16_t short_addr, uint8_t ep, uint8_t hue, uint8_t sat)
{
    uint8_t zcl[7] = {0x01, s_zcl_seq++, 0x06u, hue, sat, 0x04, 0x00};
    ESP_LOGI(TAG, "ZB-TX ColorHS NWK=0x%04X ep=%u hue=%u sat=%u", short_addr, ep, hue, sat);
    return ezsp_send_aps(short_addr, HA_PROFILE_ID, 0x0300, 1, ep, zcl, sizeof(zcl));
}

/** ZCL Color Control Move to Color Temperature (0x0A). mireds typical 153..500. */
static esp_err_t ezsp_ctrl_color_temp(uint16_t short_addr, uint8_t ep, uint16_t mireds)
{
    uint8_t zcl[7] = {0x01, s_zcl_seq++, 0x0Au, (uint8_t)(mireds & 0xFF),
                      (uint8_t)(mireds >> 8), 0x04, 0x00};
    ESP_LOGI(TAG, "ZB-TX ColorTemp NWK=0x%04X ep=%u mireds=%u", short_addr, ep,
             (unsigned)mireds);
    return ezsp_send_aps(short_addr, HA_PROFILE_ID, 0x0300, 1, ep, zcl, sizeof(zcl));
}

/**
 * Read OnOff(0x0006) / CurrentLevel(0x0008) attr 0 and wait for the device rsp.
 * FE used sync_frame; ASH needs ZCL Read Attributes over sendUnicast + latch.
 */
static esp_err_t ezsp_read_state_sync(uint16_t short_addr, uint8_t ep, bool encode_onoff,
                                      uint16_t *out_val)
{
    uint16_t cluster = encode_onoff ? ZCL_CLUSTER_ONOFF : 0x0008;
    s_attr_nwk = short_addr;
    s_attr_ep = ep;
    s_attr_cluster = cluster;
    s_attr_got = false;
    s_attr_val = 0;

    /* ZCL global: fc=0x00 | seq | cmd=0x00 read | attrId LE */
    uint8_t zcl[5] = {0x00, s_zcl_seq++, 0x00, 0x00, 0x00};
    esp_err_t err = ezsp_send_aps(short_addr, HA_PROFILE_ID, cluster, 1, ep, zcl, sizeof(zcl));
    if (err != ESP_OK) {
        return err;
    }
    /* Remote rsp arrives as incomingMessageHandler CB. Keep short to avoid starving TX. */
    TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(900);
    while (xTaskGetTickCount() < deadline) {
        uint8_t chunk[96];
        int n = uart_read_raw(chunk, sizeof(chunk), 40);
        if (n > 0) {
            feed_ash_bytes(chunk, n);
        }
        if (s_ezsp_cb_pending) {
            s_ezsp_cb_pending = false;
            ezsp_poll_one_callback();
        }
        if (s_attr_got) {
            if (out_val) {
                *out_val = s_attr_val;
            }
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    ESP_LOGW(TAG, "ZCL read %s timeout NWK=0x%04X ep=%u", encode_onoff ? "OnOff" : "Level",
             short_addr, ep);
    return ESP_ERR_TIMEOUT;
}

esp_err_t app_zigbee_gw_permit_join(uint8_t seconds)
{
    if (!app_zigbee_gw_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }
    /* API: 0 historically meant "default 60"; protocol 0 = close. Map 0 → 60. */
    if (seconds == 0) {
        seconds = 60;
    }
    if (seconds == 0xFF) {
        seconds = 254;
    }

    if (s_proto == APP_ZB_PROTO_ASH_EZSP || s_ash_got_rstack) {
        if (!s_link_ok && recover_module_link() != ESP_OK) {
            return ESP_ERR_TIMEOUT;
        }
        esp_err_t err = ezsp_permit_join(seconds);
        if (err == ESP_OK) {
            s_link_ok = true;
        }
        return err;
    }

    uint8_t data[1] = {seconds};
    uint8_t st = 0xFF;
    esp_err_t err =
        sync_frame(APP_ZB_CMD0_NWK, APP_ZB_NWK_PERMIT_JOIN, APP_ZB_ADDR_MODE_NWK, 0x0000, 0x00,
                   data, 1, 1200, APP_ZB_WAIT_LOCAL, &st, NULL, 0, NULL);
    if (err == ESP_OK) {
        s_link_ok = true;
        return ESP_OK;
    }
    if (recover_module_link() != ESP_OK) {
        ESP_LOGE(TAG, "permit_join: coordinator silent (no RX)");
        return ESP_ERR_TIMEOUT;
    }
    if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
        return ezsp_permit_join(seconds);
    }
    st = 0xFF;
    err = sync_frame(APP_ZB_CMD0_NWK, APP_ZB_NWK_PERMIT_JOIN, APP_ZB_ADDR_MODE_NWK, 0x0000, 0x00,
                     data, 1, 1200, APP_ZB_WAIT_LOCAL, &st, NULL, 0, NULL);
    if (err == ESP_OK) {
        s_link_ok = true;
    }
    return err;
}

static bool ezsp_log_network_info(void)
{
    if (ezsp_cmd(EZSP_GET_NETWORK_PARAMETERS, NULL, 0, 1500) != ESP_OK ||
        s_ezsp_last_params_len < 21) {
        ESP_LOGW(TAG, "getNetworkParameters failed plen=%u", (unsigned)s_ezsp_last_params_len);
        return false;
    }
    /*
     * EZSP: status + nodeType + EmberNetworkParameters(20) = 22 bytes (this NCP).
     * Legacy without nodeType = 21 bytes. Detect by plen.
     */
    uint8_t st = s_ezsp_last_params[0];
    const uint8_t *np;
    uint8_t node_type = 0xFF;
    if (s_ezsp_last_params_len >= 22) {
        node_type = s_ezsp_last_params[1];
        np = &s_ezsp_last_params[2];
    } else {
        np = &s_ezsp_last_params[1];
    }
    uint16_t pan = (uint16_t)np[8] | ((uint16_t)np[9] << 8);
    int8_t tx = (int8_t)np[10];
    uint8_t ch = np[11];
    s_radio_channel = ch;
    ESP_LOGI(TAG,
             "ZB-RX nwkParams status=0x%02X nodeType=%u pan=0x%04X tx=%d ch=%u "
             "epid=%02X%02X…%02X%02X plen=%u",
             st, node_type, pan, (int)tx, ch, np[0], np[1], np[6], np[7],
             (unsigned)s_ezsp_last_params_len);
    if (ch < 11 || ch > 26) {
        ESP_LOGW(TAG, "radio channel %u outside Zigbee 11..26 — devices cannot join", ch);
    }
    return true;
}

static uint8_t ezsp_parent_child_count(void)
{
    /* 0x0029 getParentChildParameters → childCount[1] parentEui[8] parentId[2] (=11B) */
    if (ezsp_cmd(EZSP_GET_PARENT_CHILD_PARAMETERS, NULL, 0, 1000) != ESP_OK ||
        s_ezsp_last_params_len < 1) {
        return 0;
    }
    uint8_t n = s_ezsp_last_params[0];
    ESP_LOGI(TAG, "ZB-RX parentChildParameters childCount=%u (end-device children only)", n);
    return n;
}

static void ezsp_scan_child_table(void)
{
    /*
     * getChildData 0x004A — only end-device children of this coordinator.
     * Routers/most bulbs appear only via trustCenterJoinHandler during permit window.
     * NOTE: NCP keeps powered-off end-devices in the child table for a long time —
     * upsert here must NOT mark online (dev_upsert no longer does).
     */
    uint8_t child_n = ezsp_parent_child_count();
    if (child_n == 0) {
        ESP_LOGI(TAG, "child table empty — waiting for ZB-RX join (not a UART fault)");
        return;
    }
    uint8_t found = 0;
    for (uint8_t i = 0; i < child_n && i < 32; i++) {
        uint8_t idx[1] = {i};
        if (ezsp_cmd(EZSP_GET_CHILD_DATA, idx, 1, 800) != ESP_OK || s_ezsp_last_params_len < 12) {
            continue;
        }
        uint8_t st = s_ezsp_last_params[0];
        if (st != EMBER_SUCCESS) {
            continue;
        }
        const uint8_t *eui = &s_ezsp_last_params[1];
        uint8_t ntype = s_ezsp_last_params[9];
        uint16_t nwk =
            (uint16_t)s_ezsp_last_params[10] | ((uint16_t)s_ezsp_last_params[11] << 8);
        if (nwk == 0 || nwk == 0xFFFE) {
            continue;
        }
        ESP_LOGI(TAG,
                 "ZB-RX child[%u] NWK=0x%04X type=%u MAC=%02X%02X%02X%02X%02X%02X%02X%02X", i, nwk,
                 ntype, eui[0], eui[1], eui[2], eui[3], eui[4], eui[5], eui[6], eui[7]);
        (void)dev_upsert(nwk, 1, ntype, eui);
        /* Identity only — do not Active_EP-probe ghosts; wait for live traffic / join. */
        found++;
    }
    if (found > 0) {
        zb_dev_nvs_save();
    }
    ESP_LOGI(TAG, "child table scan done found=%u / childCount=%u (online not implied)", found,
             child_n);
}

static void pump_pending_queries(int rounds)
{
    for (int k = 0;
         k < rounds && (s_pending_n > 0 || s_pending_ieee_n > 0 || s_pending_simple_n > 0 ||
                        s_sensor_act_n > 0);
         k++) {
        process_one_pending_query();
        vTaskDelay(pdMS_TO_TICKS(s_proto == APP_ZB_PROTO_ASH_EZSP ? 400 : 150));
    }
}

esp_err_t app_zigbee_gw_open_uart(void)
{
    esp_err_t err = app_zigbee_gw_start();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "open_uart start: %s", esp_err_to_name(err));
        return err;
    }
    (void)board_io_expander_zigbee_diag_log();
    if (!s_link_ok) {
        err = recover_module_link();
    } else if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
        /* Soft status only — never second zigbee_boot while link claimed OK. */
        bool nwk_ok = ezsp_log_network_info();
        if (!nwk_ok) {
            ESP_LOGW(TAG, "open_uart: EZSP timeout — ASH soft resync (no HW boot)");
            ezsp_ash_nudge();
            if (ash_soft_resync() != ESP_OK) {
                s_link_ok = false;
            } else {
                nwk_ok = ezsp_log_network_info();
                if (!nwk_ok) {
                    s_link_ok = false;
                }
            }
        }
        if (s_link_ok &&
            ezsp_cmd(EZSP_GET_EUI64, NULL, 0, 1000) == ESP_OK && s_ezsp_last_params_len >= 8) {
            const uint8_t *e = s_ezsp_last_params;
            ESP_LOGI(TAG, "coordinator EUI64 %02X%02X%02X%02X%02X%02X%02X%02X", e[7], e[6], e[5],
                     e[4], e[3], e[2], e[1], e[0]);
        } else if (s_link_ok && !nwk_ok) {
            s_link_ok = false;
        }
    } else {
        /* FE: version probe already done at start; log table. */
        app_zigbee_gw_log_devices();
    }
    app_zigbee_gw_update_hub_health(s_link_ok, s_link_ok ? 90 : 20, true);
    ESP_LOGI(TAG, "open_uart done link=%d proto=%d net_up=%d", (int)s_link_ok, (int)s_proto,
             (int)s_net_up);
    return s_link_ok ? ESP_OK : (err != ESP_OK ? err : ESP_ERR_TIMEOUT);
}

esp_err_t app_zigbee_gw_query_eps(uint16_t short_addr)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGI(TAG, "UI query EPS NWK=0x%04X (≈知易 02/03)", short_addr);
    (void)dev_upsert(short_addr, 1, 0, NULL);
    enqueue_ep_query(short_addr);
    pump_pending_queries(6);
    return ESP_OK;
}

esp_err_t app_zigbee_gw_query_mac(uint16_t short_addr)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    ESP_LOGI(TAG, "UI query MAC NWK=0x%04X (≈知易 02/06)", short_addr);
    (void)dev_upsert(short_addr, 1, 0, NULL);
    enqueue_ieee_query(short_addr);
    pump_pending_queries(6);
    app_zigbee_dev_t *d = dev_find_addr(short_addr);
    if (d) {
        log_dev_mac_line(short_addr, d->mac);
    }
    return ESP_OK;
}

esp_err_t app_zigbee_gw_query_simple(uint16_t short_addr, uint8_t ep)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    if (ep == 0) {
        app_zigbee_dev_t *d = dev_find_addr(short_addr);
        ep = (d && d->endpoint) ? d->endpoint : 1;
    }
    ESP_LOGI(TAG, "UI query Simple_Desc NWK=0x%04X ep=%u (≈知易 02/04)", short_addr, ep);
    (void)dev_upsert(short_addr, ep, 0, NULL);
    enqueue_simple_query(short_addr, ep);
    pump_pending_queries(6);
    return ESP_OK;
}

esp_err_t app_zigbee_gw_refresh_devices(void)
{
    if (!app_zigbee_gw_is_ready()) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_link_ok) {
        ESP_LOGW(TAG,
                 "device table: 0 usable — coordinator link down (TX ok, RX none). "
                 "Not “no Zigbee end-devices”; fix UART/RF_PWREN/ZY_RST first.");
        (void)board_io_expander_zigbee_diag_log();
        (void)recover_module_link();
    }
    const bool join_open =
        (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick);
    if (s_proto == APP_ZB_PROTO_ASH_EZSP && s_net_up && !s_ash_resync_busy) {
        if (join_open) {
            /* Quiet: UI refresh spam must not flood logs / UART during join. */
        } else {
            ezsp_scan_child_table();
            /* include_bound: clear dead room widgets so layout matches live net. */
            (void)zb_dev_prune_unreachable(true);
        }
    }
    /* After prune/child-scan, only fill missing Active_EP — never re-query the whole table. */
    if (!join_open && !s_ash_resync_busy && s_net_up && !s_ash_nak_seen) {
        size_t enq = 0;
        for (size_t i = 0; i < s_dev_n && enq < 3; i++) {
            if (!s_devs[i].online || s_devs[i].ep_count > 0) {
                continue;
            }
            enqueue_ep_query(s_devs[i].short_addr);
            enq++;
        }
        for (int k = 0;
             k < 4 && (s_pending_n > 0 || s_pending_ieee_n > 0 || s_pending_simple_n > 0 ||
                       s_sensor_act_n > 0);
             k++) {
            if (s_ash_nak_seen || s_ash_resync_busy) {
                break;
            }
            process_one_pending_query();
        }
    }
    ESP_LOGI(TAG,
             "device table: %u entries link=%d proto=%d net_up=%d join_open=%d",
             (unsigned)s_dev_n, (int)s_link_ok, (int)s_proto, (int)s_net_up, (int)join_open);
    if (s_dev_n == 0 && s_link_ok && !join_open) {
        ESP_LOGW(TAG,
                 "no sub-devices yet — open permit_join, power off other coordinators, "
                 "factory-reset device within 1m; expect ZB-RX join");
    }
    return ESP_OK;
}

size_t app_zigbee_gw_device_count(void)
{
    return s_dev_n;
}

uint16_t app_zigbee_gw_join_remaining_s(void)
{
    if (s_join_until_tick == 0) {
        return 0;
    }
    TickType_t now = xTaskGetTickCount();
    if (now >= s_join_until_tick) {
        return 0;
    }
    uint32_t left_ms = (uint32_t)(s_join_until_tick - now) * portTICK_PERIOD_MS;
    return (uint16_t)((left_ms + 999u) / 1000u);
}

const app_zigbee_dev_t *app_zigbee_gw_device_at(size_t index)
{
    if (index >= s_dev_n) {
        return NULL;
    }
    return &s_devs[index];
}

void app_zigbee_gw_log_devices(void)
{
    ESP_LOGI(TAG, "--- Zigbee devices (%u, one row per MAC) ---", (unsigned)s_dev_n);
    for (size_t i = 0; i < s_dev_n; i++) {
        char epbuf[40];
        size_t off = 0;
        epbuf[0] = '\0';
        for (uint8_t e = 0; e < s_devs[i].ep_count && off + 4 < sizeof(epbuf); e++) {
            off += (size_t)snprintf(epbuf + off, sizeof(epbuf) - off, "%s%u", e ? "," : "",
                                    (unsigned)s_devs[i].eps[e]);
        }
        ESP_LOGI(TAG,
                 "  [%u] NWK=0x%04X eps=[%s] primary=%u online=%d nodeType=%u "
                 "profile=0x%04X device=0x%04X name=%s MAC=%02X%02X%02X%02X%02X%02X%02X%02X",
                 (unsigned)i, s_devs[i].short_addr, epbuf[0] ? epbuf : "-", s_devs[i].endpoint,
                 (int)s_devs[i].online, s_devs[i].node_type, s_devs[i].profile_id,
                 s_devs[i].device_id, s_devs[i].name, s_devs[i].mac[0], s_devs[i].mac[1],
                 s_devs[i].mac[2], s_devs[i].mac[3], s_devs[i].mac[4], s_devs[i].mac[5],
                 s_devs[i].mac[6], s_devs[i].mac[7]);
    }
    ESP_LOGI(TAG, "Bind: bind_to_slot(NWK,0,room,slot); ctrl: ctrl_onoff(NWK,0,on) /* device-level */");
}

esp_err_t app_zigbee_gw_bind_to_slot(uint16_t short_addr, uint8_t ep, int room, int slot)
{
    esp_err_t err = app_zigbee_map_bind(room, slot, short_addr, ep);
    if (err == ESP_OK) {
        (void)app_zigbee_map_save();
        ESP_LOGI(TAG, "bound 0x%04X/%u → room=%d slot=%d (edit app_zigbee_map_config.h to bake in)",
                 short_addr, ep, room, slot);
    }
    return err;
}

esp_err_t app_zigbee_gw_ctrl_onoff(uint16_t short_addr, uint8_t ep, bool on)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    uint8_t eps[APP_ZB_EP_MAX];
    size_t n = dev_ctrl_eps(short_addr, ep, eps);
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n; i++) {
        ep_fanout_pace(i);
        esp_err_t e;
        if (s_proto == APP_ZB_PROTO_ASH_EZSP) {
            e = ezsp_ctrl_onoff(short_addr, eps[i], on);
        } else {
            uint8_t data[1] = {on ? APP_ZB_ONOFF_ON : APP_ZB_ONOFF_OFF};
            uint8_t st = 0xFF;
            e = sync_frame(APP_ZB_CMD0_LIGHT, APP_ZB_LIGHT_ONOFF, APP_ZB_ADDR_MODE_NWK, short_addr,
                           eps[i], data, 1, 1000, APP_ZB_WAIT_LOCAL, &st, NULL, 0, NULL);
        }
        if (e == ESP_OK) {
            app_zigbee_gw_ep_note_onoff(short_addr, eps[i], on);
        } else {
            err = e;
        }
    }
    app_zigbee_gw_update_hub_health(err == ESP_OK, err == ESP_OK ? 95 : 20, false);
    return err;
}

esp_err_t app_zigbee_gw_ctrl_toggle(uint16_t short_addr, uint8_t ep)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    /*
     * Prefer explicit On/Off when we already know the EP state.
     * Some multi-gang OEM firmwares mishandle ZCL Toggle (0x02) and flip every
     * relay; On/Off against a single dest EP stays isolated.
     */
    if (ep != 0) {
        /* Single EP: always On/Off — never ZCL Toggle (OEM multi-gang bug). */
        bool next_on = true;
        if (app_zigbee_gw_ep_on_known(short_addr, ep)) {
            next_on = !app_zigbee_gw_ep_is_on(short_addr, ep);
        }
        return app_zigbee_gw_ctrl_onoff(short_addr, ep, next_on);
    }
    /* ep==0 fan-out: per-EP On/Off from known mask (unknown EP → On). */
    uint8_t eps[APP_ZB_EP_MAX];
    size_t n = dev_ctrl_eps(short_addr, ep, eps);
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n; i++) {
        ep_fanout_pace(i);
        bool next_on = true;
        if (app_zigbee_gw_ep_on_known(short_addr, eps[i])) {
            next_on = !app_zigbee_gw_ep_is_on(short_addr, eps[i]);
        }
        esp_err_t e = app_zigbee_gw_ctrl_onoff(short_addr, eps[i], next_on);
        if (e != ESP_OK) {
            err = e;
        }
    }
    app_zigbee_gw_update_hub_health(err == ESP_OK, err == ESP_OK ? 95 : 20, false);
    return err;
}

esp_err_t app_zigbee_gw_ctrl_level(uint16_t short_addr, uint8_t ep, uint8_t level_0_100)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    if (level_0_100 > 100) {
        level_0_100 = 100;
    }
    /* 0% → Off; >0 → moveToLevelWithOnOff */
    if (level_0_100 == 0) {
        return app_zigbee_gw_ctrl_onoff(short_addr, ep, false);
    }
    uint8_t eps[APP_ZB_EP_MAX];
    size_t n = dev_ctrl_eps(short_addr, ep, eps);
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n; i++) {
        ep_fanout_pace(i);
        esp_err_t e;
        if (s_proto == APP_ZB_PROTO_ASH_EZSP || s_ash_got_rstack) {
            e = ezsp_ctrl_level(short_addr, eps[i], level_0_100);
        } else {
    uint8_t lv = (uint8_t)((level_0_100 * 254u) / 100u);
            if (lv < 1) {
                lv = 1;
            }
            uint8_t data[4] = {
                APP_ZB_LEVEL_MOVE2_ONOFF,
                lv,
                (uint8_t)(APP_ZB_LEVEL_TRANSITION_LE & 0xFF),
                (uint8_t)((APP_ZB_LEVEL_TRANSITION_LE >> 8) & 0xFF),
            };
            uint8_t st = 0xFF;
            e = sync_frame(APP_ZB_CMD0_LIGHT, APP_ZB_LIGHT_LEVEL, APP_ZB_ADDR_MODE_NWK, short_addr,
                           eps[i], data, sizeof(data), 1000, APP_ZB_WAIT_LOCAL, &st, NULL, 0, NULL);
        }
        if (e != ESP_OK) {
            err = e;
        }
    }
    app_zigbee_gw_update_hub_health(err == ESP_OK, err == ESP_OK ? 95 : 20, false);
    return err;
}

esp_err_t app_zigbee_gw_ctrl_color_hs(uint16_t short_addr, uint8_t ep, uint8_t hue_0_254,
                                      uint8_t sat_0_254)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    uint8_t eps[APP_ZB_EP_MAX];
    size_t n = dev_ctrl_eps(short_addr, ep, eps);
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n; i++) {
        ep_fanout_pace(i);
        esp_err_t e = ESP_ERR_NOT_SUPPORTED;
        if (s_proto == APP_ZB_PROTO_ASH_EZSP || s_ash_got_rstack) {
            e = ezsp_ctrl_color_hs(short_addr, eps[i], hue_0_254, sat_0_254);
        }
        if (e != ESP_OK) {
            err = e;
        }
    }
    return err;
}

esp_err_t app_zigbee_gw_ctrl_color_temp(uint16_t short_addr, uint8_t ep, uint16_t mireds)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    if (mireds < 153) {
        mireds = 153;
    }
    if (mireds > 500) {
        mireds = 500;
    }
    uint8_t eps[APP_ZB_EP_MAX];
    size_t n = dev_ctrl_eps(short_addr, ep, eps);
    esp_err_t err = ESP_OK;
    for (size_t i = 0; i < n; i++) {
        ep_fanout_pace(i);
        esp_err_t e = ESP_ERR_NOT_SUPPORTED;
        if (s_proto == APP_ZB_PROTO_ASH_EZSP || s_ash_got_rstack) {
            e = ezsp_ctrl_color_temp(short_addr, eps[i], mireds);
        }
        if (e != ESP_OK) {
            err = e;
        }
    }
    return err;
}

esp_err_t app_zigbee_gw_read_state(uint16_t short_addr, uint8_t ep, bool encode_onoff,
                                   uint16_t *out_val)
{
    if (!out_val || !app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    /* Never block the air with polls while the join window is open. */
    if (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    if (ep == 0) {
        app_zigbee_dev_t *d = dev_find_addr(short_addr);
        ep = (d && d->endpoint) ? d->endpoint : 1;
    }
    if (s_proto == APP_ZB_PROTO_ASH_EZSP || s_ash_got_rstack) {
        /* ZCL Read Attributes over sendUnicast; rsp latched in incoming handler. */
        return ezsp_read_state_sync(short_addr, ep, encode_onoff, out_val);
    }
    uint8_t attr[2] = {0x00, 0x00};
    uint8_t cmd1 = encode_onoff ? APP_ZB_LIGHT_GET_ONOFF : APP_ZB_LIGHT_GET_LEVEL;
    uint8_t st = 0xFF;
    uint8_t pl[8];
    size_t pl_n = 0;
    /* Attr reads return value in REMOTE (05/85 / 05/86), not in local ACK. */
    esp_err_t err =
        sync_frame(APP_ZB_CMD0_LIGHT, cmd1, APP_ZB_ADDR_MODE_NWK, short_addr, ep, attr,
                   sizeof(attr), 2000, APP_ZB_WAIT_REMOTE, &st, pl, sizeof(pl), &pl_n);
    if (err != ESP_OK) {
        return err;
    }
    /* payload: status, value[, ...] */
    if (pl_n < 2 || pl[0] != 0x00) {
        return ESP_ERR_NOT_FOUND;
    }
    if (encode_onoff) {
        *out_val = pl[1] ? 1u : 0u;
    } else {
        unsigned v = pl[1];
        if (v > 100) {
            v = (v * 100u) / 254u;
        }
        *out_val = (uint16_t)v;
    }
            return ESP_OK;
        }

esp_err_t app_zigbee_gw_request_climate(uint16_t short_addr, uint8_t ep)
{
    if (!app_zigbee_gw_is_ready() || short_addr == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_join_until_tick != 0 && xTaskGetTickCount() < s_join_until_tick) {
        return ESP_ERR_INVALID_STATE;
    }
    short_addr = nwk_resolve(short_addr);
    if (ep == 0) {
        app_zigbee_dev_t *d = dev_find_addr(short_addr);
        ep = (d && d->endpoint) ? d->endpoint : 1;
    }
    if (s_proto != APP_ZB_PROTO_ASH_EZSP && !s_ash_got_rstack) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    /* ZCL Read Attributes: MeasuredValue 0x0000 on Temp + Humidity clusters. */
    uint8_t zcl[5] = {0x00, s_zcl_seq++, 0x00, 0x00, 0x00};
    esp_err_t e1 =
        ezsp_send_aps(short_addr, HA_PROFILE_ID, ZCL_CLUSTER_TEMP, 1, ep, zcl, sizeof(zcl));
    zcl[1] = s_zcl_seq++;
    esp_err_t e2 =
        ezsp_send_aps(short_addr, HA_PROFILE_ID, ZCL_CLUSTER_HUMIDITY, 1, ep, zcl, sizeof(zcl));
    ESP_LOGI(TAG, "ZB-TX climate read NWK=0x%04X ep=%u temp=%s rh=%s", short_addr, ep,
             esp_err_to_name(e1), esp_err_to_name(e2));
    return (e1 == ESP_OK || e2 == ESP_OK) ? ESP_OK : e1;
}

#else /* !CONFIG_APP_ENABLE_ZIGBEE */

esp_err_t app_zigbee_gw_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_open_uart(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
bool app_zigbee_gw_is_ready(void)
{
    return false;
}
bool app_zigbee_gw_link_ok(void)
{
    return false;
}
void app_zigbee_gw_set_report_cb(app_zigbee_report_cb_t cb, void *user)
{
    (void)cb;
    (void)user;
}
esp_err_t app_zigbee_gw_permit_join(uint8_t seconds)
{
    (void)seconds;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_refresh_devices(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_query_eps(uint16_t short_addr)
{
    (void)short_addr;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_query_mac(uint16_t short_addr)
{
    (void)short_addr;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_query_simple(uint16_t short_addr, uint8_t ep)
{
    (void)short_addr;
    (void)ep;
    return ESP_ERR_NOT_SUPPORTED;
}
size_t app_zigbee_gw_device_count(void)
{
    return 0;
}
uint16_t app_zigbee_gw_join_remaining_s(void)
{
    return 0;
}
const app_zigbee_dev_t *app_zigbee_gw_device_at(size_t index)
{
    (void)index;
    return NULL;
}
void app_zigbee_gw_log_devices(void) {}
esp_err_t app_zigbee_gw_bind_to_slot(uint16_t short_addr, uint8_t ep, int room, int slot)
{
    (void)short_addr;
    (void)ep;
    (void)room;
    (void)slot;
    return ESP_ERR_NOT_SUPPORTED;
}
uint16_t app_zigbee_gw_resolve_nwk(uint16_t short_addr)
{
    return short_addr;
}
esp_err_t app_zigbee_gw_ctrl_onoff(uint16_t short_addr, uint8_t ep, bool on)
{
    (void)short_addr;
    (void)ep;
    (void)on;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_ctrl_level(uint16_t short_addr, uint8_t ep, uint8_t level_0_100)
{
    (void)short_addr;
    (void)ep;
    (void)level_0_100;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_ctrl_color_hs(uint16_t short_addr, uint8_t ep, uint8_t hue_0_254,
                                      uint8_t sat_0_254)
{
    (void)short_addr;
    (void)ep;
    (void)hue_0_254;
    (void)sat_0_254;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_ctrl_color_temp(uint16_t short_addr, uint8_t ep, uint16_t mireds)
{
    (void)short_addr;
    (void)ep;
    (void)mireds;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_ctrl_toggle(uint16_t short_addr, uint8_t ep)
{
    (void)short_addr;
    (void)ep;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_read_state(uint16_t short_addr, uint8_t ep, bool encode_onoff,
                                   uint16_t *out_val)
{
    (void)short_addr;
    (void)ep;
    (void)encode_onoff;
    (void)out_val;
    return ESP_ERR_NOT_SUPPORTED;
}
esp_err_t app_zigbee_gw_request_climate(uint16_t short_addr, uint8_t ep)
{
    (void)short_addr;
    (void)ep;
    return ESP_ERR_NOT_SUPPORTED;
}
void app_zigbee_gw_update_hub_health(bool link_ok, int health, bool post_ui_refresh)
{
    (void)link_ok;
    (void)health;
    (void)post_ui_refresh;
}

#endif /* CONFIG_APP_ENABLE_ZIGBEE */
