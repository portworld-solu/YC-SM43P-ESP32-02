/**
 * @file app_board_test_example.c
 * @brief Reference: run YC-S3-02 board tests from a worker (not compiled by default).
 *
 * To try: add this file to main/CMakeLists.txt MAIN_SRCS and call
 * app_board_test_example_start() after wifi_management_start().
 */
#include "app_board_test.h"
#include "board_eth.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "board_test_ex";

static void board_test_task(void *arg)
{
    (void)arg;
    static const app_board_test_id_t k_ids[] = {
        APP_BOARD_TEST_BACKLIGHT,
        APP_BOARD_TEST_BEEP,
        APP_BOARD_TEST_RTC,
        APP_BOARD_TEST_ALS_SCAN,
        APP_BOARD_TEST_ALS_READ,
        APP_BOARD_TEST_ZIGBEE,
        APP_BOARD_TEST_ETH,
        APP_BOARD_TEST_ETH_SPEED,
        APP_BOARD_TEST_RS485,
        APP_BOARD_TEST_GPIO_OUT,
    };

    for (size_t i = 0; i < sizeof(k_ids) / sizeof(k_ids[0]); i++) {
        app_board_test_result_t r = {0};
        (void)app_board_test_run(k_ids[i], &r);
        app_board_test_log_result(&r);
        if (k_ids[i] == APP_BOARD_TEST_ETH_SPEED) {
            while (board_eth_speed_test_busy()) {
                vTaskDelay(pdMS_TO_TICKS(100));
            }
            board_eth_speed_result_t spd = {0};
            board_eth_speed_test_get(&spd);
            ESP_LOGI(TAG, "eth speed: pass=%d warn=%d %s", (int)spd.pass, (int)spd.warn, spd.summary);
        }
        vTaskDelay(pdMS_TO_TICKS(200));
    }
    vTaskDelete(NULL);
}

void app_board_test_example_start(void)
{
    if (xTaskCreate(board_test_task, "board_test", 6144, NULL, 3, NULL) != pdPASS) {
        ESP_LOGW(TAG, "failed to start board_test task");
    }
}
