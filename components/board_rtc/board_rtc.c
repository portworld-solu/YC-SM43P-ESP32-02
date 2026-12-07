#include "board_rtc.h"

#include "board_io_expander.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "hym8563.h"
#include "sdkconfig.h"
#include "withthewind_board_lvgl_init.h"

#include <sys/time.h>
#include <stdio.h>
#include <string.h>

static const char *TAG = "board_rtc";

static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static board_rtc_snapshot_t s_snap;
static bool s_present;
static volatile int s_i2c_pause;

static void board_rtc_apply_datetime_to_snap(const hym8563_datetime_t *dt, board_rtc_snapshot_t *snap)
{
    memset(snap, 0, sizeof(*snap));
    if (dt != NULL && dt->valid) {
        (void)hym8563_to_struct_tm(dt, &snap->tm);
    }
    snap->valid = dt != NULL && dt->valid;
    snap->voltage_low = dt != NULL && dt->voltage_low;
    snap->int_active = board_io_expander_rtc_int_active();
}

static esp_err_t board_rtc_settimeofday_from_dt(const hym8563_datetime_t *dt)
{
    if (dt == NULL || !dt->valid) {
        return ESP_ERR_INVALID_STATE;
    }
    struct tm tm_local = {0};
    if (hym8563_to_struct_tm(dt, &tm_local) != ESP_OK) {
        return ESP_ERR_INVALID_STATE;
    }
    time_t epoch = mktime(&tm_local);
    if (epoch < 0) {
        ESP_LOGW(TAG, "mktime failed");
        return ESP_ERR_INVALID_STATE;
    }
    struct timeval tv = {
        .tv_sec = epoch,
        .tv_usec = 0,
    };
    if (settimeofday(&tv, NULL) != 0) {
        return ESP_FAIL;
    }
    ESP_LOGI(TAG, "system time synced from RTC");
    return ESP_OK;
}

static void board_rtc_sync_system_once(const hym8563_datetime_t *dt)
{
#if defined(CONFIG_APP_RTC_SYNC_SYSTEM_TIME) && CONFIG_APP_RTC_SYNC_SYSTEM_TIME
    (void)board_rtc_settimeofday_from_dt(dt);
#else
    (void)dt;
#endif
}

static void board_rtc_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(200));
    int fail_streak = 0;

    while (1) {
        if (s_i2c_pause > 0) {
            vTaskDelay(pdMS_TO_TICKS(CONFIG_APP_RTC_POLL_MS));
            continue;
        }

        hym8563_datetime_t dt = {0};
        const esp_err_t err = hym8563_read_datetime(&dt);
        board_rtc_snapshot_t snap = {0};

        if (err == ESP_OK) {
            board_rtc_apply_datetime_to_snap(&dt, &snap);
            fail_streak = 0;
        } else {
            /* Skip expander INT read on I2C fail — same bus is already sick. */
            if (++fail_streak == 1 || (fail_streak % 60) == 0) {
                ESP_LOGW(TAG, "poll read fail (%d): %s", fail_streak, esp_err_to_name(err));
            }
        }

        if (xSemaphoreTake(s_lock, pdMS_TO_TICKS(50)) == pdTRUE) {
            s_snap = snap;
            xSemaphoreGive(s_lock);
        }

        vTaskDelay(pdMS_TO_TICKS(CONFIG_APP_RTC_POLL_MS));
    }
}

void board_rtc_pause_i2c(bool pause)
{
#if CONFIG_APP_ENABLE_RTC
    if (pause) {
        s_i2c_pause++;
    } else if (s_i2c_pause > 0) {
        s_i2c_pause--;
    }
#else
    (void)pause;
#endif
}

esp_err_t board_rtc_init(void)
{
#if CONFIG_APP_ENABLE_RTC
    i2c_master_bus_handle_t bus = board_i2c_get_handle();
    if (bus == NULL) {
        ESP_LOGW(TAG, "I2C bus not ready");
        return ESP_ERR_INVALID_STATE;
    }

    esp_err_t err = hym8563_init(bus, CONFIG_APP_RTC_I2C_ADDR);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "HYM8563 init failed: %s", esp_err_to_name(err));
        s_present = false;
        return err;
    }

    hym8563_datetime_t dt = {0};
    if (hym8563_read_datetime(&dt) == ESP_OK) {
        board_rtc_sync_system_once(&dt);
    }

    s_present = true;
    s_lock = xSemaphoreCreateMutex();
    if (s_lock == NULL) {
        return ESP_ERR_NO_MEM;
    }

    /* I2C master + ESP_LOG on error needs >2KB; 4KB avoids rtc8563 overflow under bus contention. */
    const uint32_t stack = 4096;
    if (xTaskCreatePinnedToCoreWithCaps(board_rtc_task, "rtc8563", stack, NULL, 2, &s_task, tskNO_AFFINITY,
                                        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) != pdPASS) {
        if (xTaskCreatePinnedToCoreWithCaps(board_rtc_task, "rtc8563", stack, NULL, 2, &s_task, tskNO_AFFINITY,
                                            MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
            if (xTaskCreate(board_rtc_task, "rtc8563", stack, NULL, 2, &s_task) != pdPASS) {
                return ESP_ERR_NO_MEM;
            }
        }
    }

    ESP_LOGI(TAG, "HYM8563 on TP I2C, poll %d ms", CONFIG_APP_RTC_POLL_MS);
    return ESP_OK;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

bool board_rtc_is_available(void)
{
#if CONFIG_APP_ENABLE_RTC
    return s_present;
#else
    return false;
#endif
}

bool board_rtc_get_snapshot(board_rtc_snapshot_t *out)
{
#if CONFIG_APP_ENABLE_RTC
    if (!s_present || s_lock == NULL || out == NULL) {
        return false;
    }
    if (xSemaphoreTake(s_lock, 0) != pdTRUE) {
        return false;
    }
    *out = s_snap;
    xSemaphoreGive(s_lock);
    return s_snap.valid;
#else
    (void)out;
    return false;
#endif
}

esp_err_t board_rtc_set_time(const struct tm *tm)
{
#if CONFIG_APP_ENABLE_RTC
    if (!s_present) {
        return ESP_ERR_INVALID_STATE;
    }
    if (tm == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    hym8563_datetime_t dt = {0};
    if (hym8563_from_struct_tm(tm, &dt) != ESP_OK) {
        return ESP_ERR_INVALID_ARG;
    }

    esp_err_t err = hym8563_write_datetime(&dt);
    if (err != ESP_OK) {
        return err;
    }

    if (s_lock != NULL && xSemaphoreTake(s_lock, pdMS_TO_TICKS(100)) == pdTRUE) {
        board_rtc_apply_datetime_to_snap(&dt, &s_snap);
        xSemaphoreGive(s_lock);
    }
    return ESP_OK;
#else
    (void)tm;
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

esp_err_t board_rtc_sync_system_time(void)
{
#if CONFIG_APP_ENABLE_RTC
    if (!s_present) {
        return ESP_ERR_INVALID_STATE;
    }

    hym8563_datetime_t dt = {0};
    if (hym8563_read_datetime(&dt) != ESP_OK || !dt.valid) {
        return ESP_ERR_INVALID_STATE;
    }
    return board_rtc_settimeofday_from_dt(&dt);
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

void board_rtc_format_clock(const board_rtc_snapshot_t *snap, char *buf, size_t len)
{
    if (buf == NULL || len == 0) {
        return;
    }
    if (snap == NULL || !snap->valid) {
        snprintf(buf, len, "--:--:--");
        return;
    }
    snprintf(buf, len, "%02d:%02d:%02d", snap->tm.tm_hour, snap->tm.tm_min, snap->tm.tm_sec);
}

void board_rtc_format_datetime(const board_rtc_snapshot_t *snap, char *buf, size_t len, bool show_flags)
{
    if (buf == NULL || len == 0) {
        return;
    }
    if (snap == NULL || !snap->valid) {
        snprintf(buf, len, "--");
        return;
    }
    if (show_flags) {
        snprintf(buf, len, "%04d-%02d-%02d %02d:%02d:%02d%s%s", snap->tm.tm_year + 1900, snap->tm.tm_mon + 1,
                 snap->tm.tm_mday, snap->tm.tm_hour, snap->tm.tm_min, snap->tm.tm_sec,
                 snap->voltage_low ? " VL" : "", snap->int_active ? " INT" : "");
    } else {
        snprintf(buf, len, "%04d-%02d-%02d %02d:%02d:%02d", snap->tm.tm_year + 1900, snap->tm.tm_mon + 1,
                 snap->tm.tm_mday, snap->tm.tm_hour, snap->tm.tm_min, snap->tm.tm_sec);
    }
}

