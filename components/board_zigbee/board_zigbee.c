/**
 * @file board_zigbee.c
 * UART0 复用 + ZYZBP008-GW07 探测。
 *
 * 硬件 (YC-S3-02):
 *   UART0 TXD0/RXD0 (GPIO43/44) → GT4157 → Zigbee(NC) / RS485(NO)
 *   NCA9555: GPIO_SW(P1.2), RF_PWREN_H(P1.3), ZY_RST(P1.4), ZY_PA00(P1.5)
 */
#include "board_zigbee.h"
#include "board_uart_mux.h"

#include "sdkconfig.h"

#include "esp_check.h"
#include "esp_log.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

#if CONFIG_APP_ENABLE_ZIGBEE
#include "board_io_expander.h"
#endif

static const char *TAG = "board_zb";

#define ZB_UART_NUM UART_NUM_0
#define ZB_TX_GPIO  GPIO_NUM_43
#define ZB_RX_GPIO  GPIO_NUM_44

#if CONFIG_APP_ENABLE_ZIGBEE
static board_uart0_route_cb_t s_route_cb;
static void *s_route_user;
static bool s_uart_installed;

static void zb_sanitize(char *s, size_t n)
{
    for (size_t i = 0; i < n && s[i]; i++) {
        if ((unsigned char)s[i] < 0x20 || (unsigned char)s[i] > 0x7E) {
            s[i] = '.';
        }
    }
}

static esp_err_t zb_uart_open(int baud)
{
    const bool already = uart_is_driver_installed(ZB_UART_NUM);
    if (!already) {
        esp_err_t err = uart_driver_install(ZB_UART_NUM, 2048, 2048, 0, NULL, 0);
        if (err == ESP_ERR_INVALID_STATE) {
            /* race */
        } else if (err != ESP_OK) {
            ESP_LOGW(TAG, "uart_driver_install: %s", esp_err_to_name(err));
            return err;
        }
    }
    s_uart_installed = true;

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
            uart_set_pin(ZB_UART_NUM, ZB_TX_GPIO, ZB_RX_GPIO, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE), TAG,
            "set_pin");
    }
    uart_flush(ZB_UART_NUM);
    uart_flush_input(ZB_UART_NUM);
    return ESP_OK;
}

static int zb_uart_read(char *buf, size_t cap, int wait_ms)
{
    if (cap == 0) {
        return 0;
    }
    int n = uart_read_bytes(ZB_UART_NUM, (uint8_t *)buf, cap - 1, pdMS_TO_TICKS(wait_ms));
    if (n < 0) {
        n = 0;
    }
    buf[n] = '\0';
    zb_sanitize(buf, (size_t)n);
    return n;
}

static bool zb_resp_looks_ok(const char *s)
{
    if (s == NULL || s[0] == '\0') {
        return false;
    }
    return strstr(s, "OK") != NULL || strstr(s, "ok") != NULL || strstr(s, "Ready") != NULL ||
           strstr(s, "ready") != NULL || strstr(s, "ZYZB") != NULL;
}

static bool zb_try_at(char *resp, size_t resp_cap)
{
    static const char *const cmds[] = {"AT\r\n", "AT\r", "ATI\r\n", "AT+VER\r\n"};
    for (size_t i = 0; i < sizeof(cmds) / sizeof(cmds[0]); i++) {
        uart_flush_input(ZB_UART_NUM);
        (void)uart_write_bytes(ZB_UART_NUM, cmds[i], strlen(cmds[i]));
        (void)uart_wait_tx_idle_polling(ZB_UART_NUM);
        int n = zb_uart_read(resp, resp_cap, 350);
        if (n <= 0) {
            n = zb_uart_read(resp, resp_cap, 350);
        }
        if (zb_resp_looks_ok(resp) || (n > 0 && strstr(resp, "AT") != NULL)) {
            return zb_resp_looks_ok(resp) || n >= 2;
        }
    }
    return false;
}
#endif /* CONFIG_APP_ENABLE_ZIGBEE */

void board_uart0_set_route_callback(board_uart0_route_cb_t cb, void *user)
{
#if CONFIG_APP_ENABLE_ZIGBEE
    s_route_cb = cb;
    s_route_user = user;
#else
    (void)cb;
    (void)user;
#endif
}

esp_err_t board_uart0_set_route(board_uart0_route_t route, const board_uart0_switch_opt_t *opt)
{
#if !CONFIG_APP_ENABLE_ZIGBEE
    (void)route;
    (void)opt;
    return ESP_ERR_NOT_SUPPORTED;
#else
    board_uart0_switch_opt_t dflt = {
        .power_zigbee = (route == BOARD_UART0_ZIGBEE),
        .reset_zigbee = (route == BOARD_UART0_ZIGBEE),
        .settle = true,
    };
    if (opt == NULL) {
        opt = &dflt;
    }

    esp_err_t err = ESP_OK;
    if (route == BOARD_UART0_ZIGBEE) {
        err = board_io_expander_uart_mux_set(BOARD_UART_MUX_ZIGBEE);
        if (err != ESP_OK) {
            return err;
        }
        if (opt->settle) {
            vTaskDelay(pdMS_TO_TICKS(15));
        }
        if (opt->power_zigbee) {
            ESP_RETURN_ON_ERROR(board_io_expander_zigbee_power(true), TAG, "pwr");
            vTaskDelay(pdMS_TO_TICKS(80));
        }
        if (opt->reset_zigbee) {
            (void)board_io_expander_zigbee_reset_pulse();
            vTaskDelay(pdMS_TO_TICKS(200));
        }
    } else {
        (void)board_io_expander_zigbee_power(false);
        err = board_io_expander_uart_mux_set(BOARD_UART_MUX_RS485);
        if (err != ESP_OK) {
            return err;
        }
        if (opt->settle) {
            vTaskDelay(pdMS_TO_TICKS(15));
        }
    }

    if (s_route_cb) {
        s_route_cb(route, s_route_user);
    }
    ESP_LOGI(TAG, "UART0 route → %s", route == BOARD_UART0_ZIGBEE ? "Zigbee" : "RS485");
    return ESP_OK;
#endif
}

esp_err_t board_uart0_claim_zigbee(void)
{
    board_uart0_switch_opt_t opt = {.power_zigbee = true, .reset_zigbee = true, .settle = true};
    return board_uart0_set_route(BOARD_UART0_ZIGBEE, &opt);
}

esp_err_t board_uart0_claim_rs485(void)
{
    board_uart0_switch_opt_t opt = {.power_zigbee = false, .reset_zigbee = false, .settle = true};
    return board_uart0_set_route(BOARD_UART0_RS485, &opt);
}

board_uart0_route_t board_uart0_get_route(void)
{
#if !CONFIG_APP_ENABLE_ZIGBEE
    return BOARD_UART0_RS485;
#else
    return board_io_expander_uart_mux_get() == BOARD_UART_MUX_ZIGBEE ? BOARD_UART0_ZIGBEE
                                                                      : BOARD_UART0_RS485;
#endif
}

bool board_uart0_is_zigbee(void)
{
    return board_uart0_get_route() == BOARD_UART0_ZIGBEE;
}

esp_err_t board_zigbee_select_mode(bool zigbee)
{
    return zigbee ? board_uart0_claim_zigbee() : board_uart0_claim_rs485();
}

bool board_zigbee_is_selected(void)
{
    return board_uart0_is_zigbee();
}

esp_err_t board_zigbee_probe(board_zigbee_probe_result_t *out, bool keep_zigbee_mux)
{
    ESP_RETURN_ON_FALSE(out != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    memset(out, 0, sizeof(*out));
#if !CONFIG_APP_ENABLE_ZIGBEE
    snprintf(out->hint, sizeof(out->hint), "Zigbee 未启用");
    return ESP_ERR_NOT_SUPPORTED;
#else
    esp_err_t err = board_uart0_claim_zigbee();
    out->mux_ok = (err == ESP_OK);
    out->power_ok = (err == ESP_OK);
    out->reset_ok = (err == ESP_OK);
    if (err != ESP_OK) {
        snprintf(out->hint, sizeof(out->hint), "claim Zigbee: %s", esp_err_to_name(err));
        return err;
    }

    /* 模组冷启动再等一会，再扫波特率 */
    vTaskDelay(pdMS_TO_TICKS(150));

    const int bauds[] = {115200, 57600, 38400, 9600};
    bool any_uart = false;
    for (size_t i = 0; i < sizeof(bauds) / sizeof(bauds[0]); i++) {
        if (zb_uart_open(bauds[i]) != ESP_OK) {
            continue;
        }
        out->baud = bauds[i];
        out->uart_ok = true;
        any_uart = true;

        int n = zb_uart_read(out->banner, sizeof(out->banner), 200);
        if (n <= 0) {
            n = zb_uart_read(out->banner, sizeof(out->banner), 400);
        }

        if (zb_try_at(out->at_resp, sizeof(out->at_resp))) {
            out->at_ok = true;
            break;
        }
        if (out->at_resp[0] == '\0' && out->banner[0] != '\0') {
            strncpy(out->at_resp, out->banner, sizeof(out->at_resp) - 1);
        }
        if (zb_resp_looks_ok(out->banner)) {
            out->at_ok = true;
            break;
        }
    }

    if (!any_uart) {
        snprintf(out->hint, sizeof(out->hint), "UART0 打开失败");
        err = ESP_FAIL;
    } else if (out->at_ok) {
        snprintf(out->hint, sizeof(out->hint), "AT OK @%d", out->baud);
        err = ESP_OK;
    } else if (out->banner[0] != '\0' || out->at_resp[0] != '\0') {
        snprintf(out->hint, sizeof(out->hint), "链路有回显 @%d（非标准AT）", out->baud);
        err = ESP_OK;
    } else {
        snprintf(out->hint, sizeof(out->hint), "无应答(查模组供电/天线)");
        err = ESP_ERR_TIMEOUT;
    }

    if (!keep_zigbee_mux) {
        (void)board_uart0_claim_rs485();
    }
    return err;
#endif
}

