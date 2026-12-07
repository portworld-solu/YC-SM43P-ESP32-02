#pragma once
/**
 * @file app_board_test.h
 * @brief YC-S3-02 board bring-up / self-test API (mirrors esp32_s3_frame TB_RUN_*).
 *
 * Call from a worker task — never from the LVGL thread for ALS/Zigbee/ETH speed.
 */

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    APP_BOARD_TEST_BACKLIGHT = 0, /**< 25% → 100% → restore */
    APP_BOARD_TEST_BEEP,           /**< short beep pulse */
    APP_BOARD_TEST_ALS_SCAN,       /**< scan TP I2C for ALS */
    APP_BOARD_TEST_ALS_READ,       /**< probe + read lux/PS once */
    APP_BOARD_TEST_ALS_IR,         /**< proximity arm + IR blink if supported */
    APP_BOARD_TEST_ZIGBEE,         /**< AT probe then restore RS485 */
    APP_BOARD_TEST_ETH,            /**< ensure_init + link/IP summary */
    APP_BOARD_TEST_ETH_SPEED,      /**< start async speed test */
    APP_BOARD_TEST_RS485,          /**< write probe frame if RS485 ready */
    APP_BOARD_TEST_RTC,            /**< snapshot / format clock */
    APP_BOARD_TEST_GPIO_OUT,       /**< pulse RS485 DE / GPIO_OUT */
} app_board_test_id_t;

typedef enum {
    APP_BOARD_TEST_PASS = 0,
    APP_BOARD_TEST_WARN,
    APP_BOARD_TEST_FAIL,
    APP_BOARD_TEST_SKIP,
} app_board_test_verdict_t;

typedef struct {
    app_board_test_id_t id;
    app_board_test_verdict_t verdict;
    esp_err_t err;
    char summary[160];
} app_board_test_result_t;

/**
 * Run one board test (mostly synchronous).
 * ETH_SPEED only starts the background task — poll with board_eth_speed_test_*.
 */
esp_err_t app_board_test_run(app_board_test_id_t id, app_board_test_result_t *out);

/** Human-readable name for logs / UI. */
const char *app_board_test_name(app_board_test_id_t id);

/** Optional helper: ESP_LOGI the result. */
void app_board_test_log_result(const app_board_test_result_t *r);

#ifdef __cplusplus
}
#endif
