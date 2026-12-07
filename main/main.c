/**
 * YC-S3-02 · LVGL9 · ESP-EFC + GIF demo
 */
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_err.h"
#include "esp_check.h"
#include "esp_task_wdt.h"
#include "lvgl.h"
#include "gui_task.h"
#include "lvgl_rt_tuning.h"
#include "esp_lvgl_port.h"

#include "withthewind_board_lvgl_init.h"
#include "wifi_management.h"
#include "sdkconfig.h"
#if defined(CONFIG_APP_USE_SPIFFS_UI_ASSETS) && CONFIG_APP_USE_SPIFFS_UI_ASSETS
#include "app_spiffs.h"
#endif
#include "efc_demo.h"

static const char *TAG = "efc_app";

static lv_timer_t *s_refr_timer_paused;
static esp_task_wdt_config_t s_wdt_cfg_saved;
static bool s_wdt_cfg_saved_valid;

static void app_lvgl_first_refr_then_backlight(void *user_data)
{
    (void)user_data;

    lv_display_t *disp = lv_display_get_default();
    if (disp != NULL) {
        lv_obj_t *scr = lv_screen_active();
        if (scr != NULL) {
            lv_obj_invalidate(scr);
        }
        lv_refr_now(disp);
    }

    if (s_refr_timer_paused != NULL) {
        lv_timer_resume(s_refr_timer_paused);
        s_refr_timer_paused = NULL;
    }

    (void)board_backlight_on();

    if (s_wdt_cfg_saved_valid) {
        (void)esp_task_wdt_reconfigure(&s_wdt_cfg_saved);
        s_wdt_cfg_saved_valid = false;
    }
}

static void app_wdt_relax_for_lvgl_init(void)
{
#if CONFIG_ESP_TASK_WDT_EN && CONFIG_ESP_TASK_WDT_INIT
    s_wdt_cfg_saved = (esp_task_wdt_config_t) {
        .timeout_ms = CONFIG_ESP_TASK_WDT_TIMEOUT_S * 1000,
        .idle_core_mask = 0,
        .trigger_panic = false,
    };
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    s_wdt_cfg_saved.idle_core_mask |= (1 << 0);
#endif
#if CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
    s_wdt_cfg_saved.idle_core_mask |= (1 << 1);
#endif

    esp_task_wdt_config_t relaxed = s_wdt_cfg_saved;
    relaxed.timeout_ms = 60000;
    relaxed.idle_core_mask &= ~(1 << 1);

    if (esp_task_wdt_reconfigure(&relaxed) == ESP_OK) {
        s_wdt_cfg_saved_valid = true;
    }
#else
    s_wdt_cfg_saved_valid = false;
#endif
}

void app_main(void)
{
    ESP_ERROR_CHECK(wifi_management_foundation_init());

#if defined(CONFIG_APP_USE_SPIFFS_UI_ASSETS) && CONFIG_APP_USE_SPIFFS_UI_ASSETS
    ESP_ERROR_CHECK(app_spiffs_mount());
#endif

    lvgl_port_cfg_t lvgl_cfg = ESP_LVGL_PORT_INIT_CONFIG();
    lvgl_rt_fill_port_cfg(&lvgl_cfg);

    ESP_ERROR_CHECK(board_display_start_with_lvgl_cfg(&lvgl_cfg));
    ESP_ERROR_CHECK(lvgl_rt_start_hw_tick_1ms());
    (void)board_backlight_init();

    lvgl_port_lock(0);

    lv_display_t *disp = lv_display_get_default();
    s_refr_timer_paused = NULL;
    if (disp != NULL) {
        s_refr_timer_paused = lv_display_get_refr_timer(disp);
        if (s_refr_timer_paused != NULL) {
            lv_timer_pause(s_refr_timer_paused);
        }
    }

    app_wdt_relax_for_lvgl_init();

    ESP_LOGI(TAG, "starting LVGL9 EFC+GIF demo");
    ESP_ERROR_CHECK(efc_demo_start());

    if (disp != NULL) {
        lv_obj_invalidate(lv_screen_active());
    }

    if (lv_async_call(app_lvgl_first_refr_then_backlight, NULL) != LV_RESULT_OK) {
        ESP_LOGW(TAG, "lv_async_call(first_refr) failed; painting synchronously");
        app_lvgl_first_refr_then_backlight(NULL);
    }

    lvgl_port_unlock();

    gui_task_init();
}
