#include "app_board_test.h"

#include "app_beep.h"
#include "app_gpio_out.h"
#include "app_rs485.h"
#include "board_als.h"
#include "board_eth.h"
#include "board_ethernet_ch390.h"
#include "board_rtc.h"
#include "board_uart_mux.h"
#include "board_zigbee.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "withthewind_board_lvgl_init.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "board_test";

const char *app_board_test_name(app_board_test_id_t id)
{
    switch (id) {
    case APP_BOARD_TEST_BACKLIGHT: return "backlight";
    case APP_BOARD_TEST_BEEP: return "beep";
    case APP_BOARD_TEST_ALS_SCAN: return "als_scan";
    case APP_BOARD_TEST_ALS_READ: return "als_read";
    case APP_BOARD_TEST_ALS_IR: return "als_ir";
    case APP_BOARD_TEST_ZIGBEE: return "zigbee";
    case APP_BOARD_TEST_ETH: return "eth";
    case APP_BOARD_TEST_ETH_SPEED: return "eth_speed";
    case APP_BOARD_TEST_RS485: return "rs485";
    case APP_BOARD_TEST_RTC: return "rtc";
    case APP_BOARD_TEST_GPIO_OUT: return "gpio_out";
    default: return "unknown";
    }
}

static void fill(app_board_test_result_t *out, app_board_test_id_t id, app_board_test_verdict_t v,
                 esp_err_t err, const char *fmt, ...)
{
    if (out == NULL) {
        return;
    }
    out->id = id;
    out->verdict = v;
    out->err = err;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(out->summary, sizeof(out->summary), fmt, ap);
    va_end(ap);
}

esp_err_t app_board_test_run(app_board_test_id_t id, app_board_test_result_t *out)
{
    app_board_test_result_t local = {0};
    if (out == NULL) {
        out = &local;
    }
    memset(out, 0, sizeof(*out));
    out->id = id;

    switch (id) {
    case APP_BOARD_TEST_BACKLIGHT: {
        (void)board_backlight_set(25);
        vTaskDelay(pdMS_TO_TICKS(200));
        (void)board_backlight_set(100);
        vTaskDelay(pdMS_TO_TICKS(200));
        (void)board_backlight_set(80);
        fill(out, id, APP_BOARD_TEST_PASS, ESP_OK, "backlight 25→100→80");
        return ESP_OK;
    }
    case APP_BOARD_TEST_BEEP: {
        esp_err_t err = app_beep_pulse(80);
        fill(out, id, err == ESP_OK ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_FAIL, err,
             err == ESP_OK ? "beep ok" : "beep: %s", esp_err_to_name(err));
        return err;
    }
    case APP_BOARD_TEST_ALS_SCAN: {
#if CONFIG_APP_ENABLE_ALS
        board_als_scan_t scan = {0};
        esp_err_t err = board_als_scan_bus(&scan);
        fill(out, id, err == ESP_OK ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_FAIL, err, "%s",
             scan.summary[0] ? scan.summary : esp_err_to_name(err));
        return err;
#else
        fill(out, id, APP_BOARD_TEST_SKIP, ESP_ERR_NOT_SUPPORTED, "ALS disabled");
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    case APP_BOARD_TEST_ALS_READ: {
#if CONFIG_APP_ENABLE_ALS
        (void)board_als_probe();
        board_als_sample_t s = {0};
        esp_err_t err = board_als_read(&s);
        if (err != ESP_OK) {
            fill(out, id, APP_BOARD_TEST_FAIL, err, "read: %s", esp_err_to_name(err));
            return err;
        }
        fill(out, id, s.ready ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_WARN, ESP_OK,
             "chip=%u lux=%.1f ps=%u int=%d", (unsigned)s.chip, (double)s.lux, (unsigned)s.ps,
             (int)s.int_high);
        return ESP_OK;
#else
        fill(out, id, APP_BOARD_TEST_SKIP, ESP_ERR_NOT_SUPPORTED, "ALS disabled");
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    case APP_BOARD_TEST_ALS_IR: {
#if CONFIG_APP_ENABLE_ALS
        (void)board_als_proximity_arm(true);
        esp_err_t err = board_als_ir_blink(3);
        (void)board_als_proximity_arm(false);
        if (err == ESP_ERR_NOT_SUPPORTED) {
            fill(out, id, APP_BOARD_TEST_WARN, err, "IR blink N/S (chip); proximity armed");
            return ESP_OK;
        }
        fill(out, id, err == ESP_OK ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_FAIL, err, "ir_blink: %s",
             esp_err_to_name(err));
        return err;
#else
        fill(out, id, APP_BOARD_TEST_SKIP, ESP_ERR_NOT_SUPPORTED, "ALS disabled");
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    case APP_BOARD_TEST_ZIGBEE: {
#if CONFIG_APP_ENABLE_ZIGBEE
        board_zigbee_probe_result_t zb = {0};
#if defined(CONFIG_APP_ENABLE_ZIGBEE_GW) && CONFIG_APP_ENABLE_ZIGBEE_GW
        /* Product Zigbee gateway: do not flip UART0 back to RS485 after probe. */
        esp_err_t err = board_zigbee_probe(&zb, true);
#else
        esp_err_t err = board_zigbee_probe(&zb, false);
#endif
        fill(out, id, zb.at_ok ? APP_BOARD_TEST_PASS : (err == ESP_OK ? APP_BOARD_TEST_WARN : APP_BOARD_TEST_FAIL),
             err, "%s", zb.hint[0] ? zb.hint : esp_err_to_name(err));
        return err;
#else
        fill(out, id, APP_BOARD_TEST_SKIP, ESP_ERR_NOT_SUPPORTED, "Zigbee disabled");
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    case APP_BOARD_TEST_ETH: {
        board_eth_clear_init_backoff();
        esp_err_t err = board_eth_ensure_init();
        int mbps = 0;
        bool fd = false, up = false;
        (void)board_eth_get_link_info(&mbps, &fd, &up);
        char ip[16] = {0};
        bool has_ip = board_ethernet_ch390_get_ip(ip, sizeof(ip));
        fill(out, id,
             (err == ESP_OK && up) ? APP_BOARD_TEST_PASS : (err == ESP_OK ? APP_BOARD_TEST_WARN : APP_BOARD_TEST_FAIL),
             err, "%s link=%d %dM ip=%s", board_eth_init_hint(), (int)up, mbps, has_ip ? ip : "-");
        return err;
    }
    case APP_BOARD_TEST_ETH_SPEED: {
        esp_err_t err = board_eth_speed_test_start();
        fill(out, id, err == ESP_OK ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_FAIL, err,
             err == ESP_OK ? "speed test started (poll board_eth_speed_test_*)" : "%s",
             esp_err_to_name(err));
        return err;
    }
    case APP_BOARD_TEST_RS485: {
        if (!app_rs485_is_ready() || app_rs485_is_suspended()) {
            fill(out, id, APP_BOARD_TEST_SKIP, ESP_ERR_INVALID_STATE,
                 app_rs485_is_suspended() ? "UART0 held by Zigbee" : "RS485 not init");
            return ESP_ERR_INVALID_STATE;
        }
        const uint8_t probe[] = {0x01, 0x03, 0x00, 0x00, 0x00, 0x01, 0x84, 0x0A};
        esp_err_t err = app_rs485_write(probe, sizeof(probe), 500);
        fill(out, id, err == ESP_OK ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_FAIL, err, "tx probe: %s",
             esp_err_to_name(err));
        return err;
    }
    case APP_BOARD_TEST_RTC: {
#if CONFIG_APP_ENABLE_RTC
        if (!board_rtc_is_available()) {
            (void)board_rtc_init();
        }
        board_rtc_snapshot_t snap = {0};
        bool ok = board_rtc_get_snapshot(&snap);
        char clock[24] = {0};
        board_rtc_format_clock(&snap, clock, sizeof(clock));
        fill(out, id, ok ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_WARN, ok ? ESP_OK : ESP_ERR_INVALID_STATE,
             "rtc %s", clock);
        return ok ? ESP_OK : ESP_ERR_INVALID_STATE;
#else
        fill(out, id, APP_BOARD_TEST_SKIP, ESP_ERR_NOT_SUPPORTED, "RTC disabled");
        return ESP_ERR_NOT_SUPPORTED;
#endif
    }
    case APP_BOARD_TEST_GPIO_OUT: {
        esp_err_t err = app_gpio_out_set(true);
        vTaskDelay(pdMS_TO_TICKS(50));
        esp_err_t err2 = app_gpio_out_set(false);
        esp_err_t e = (err == ESP_OK) ? err2 : err;
        fill(out, id, e == ESP_OK ? APP_BOARD_TEST_PASS : APP_BOARD_TEST_FAIL, e, "GPIO_OUT pulse");
        return e;
    }
    default:
        fill(out, id, APP_BOARD_TEST_FAIL, ESP_ERR_INVALID_ARG, "bad id");
        return ESP_ERR_INVALID_ARG;
    }
}

void app_board_test_log_result(const app_board_test_result_t *r)
{
    if (r == NULL) {
        return;
    }
    ESP_LOGI(TAG, "%s → %d %s", app_board_test_name(r->id), (int)r->verdict, r->summary);
}
