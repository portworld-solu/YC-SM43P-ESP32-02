/**
 * @file hym8563.h
 * @brief HYM8563TS (PCF8563 兼容) 芯片 I2C 驱动 — 组件内部使用，不对外暴露。
 *
 * 二次开发请使用 include/frame_rtc.h 中的 frame_rtc_* 公开 API。
 */
#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/** HYM8563 默认 7-bit I2C 地址 */
#define HYM8563_DEFAULT_ADDR 0x51

/** 从芯片寄存器解析出的日期时间 */
typedef struct {
    int sec;
    int min;
    int hour;
    int mday;
    int wday;
    int mon;
    int year;
    bool valid;         /**< 时间字段范围合法且 VL=0 */
    bool voltage_low;   /**< VL 位：备份电池电压过低，时间不可信 */
} hym8563_datetime_t;

esp_err_t hym8563_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit);
esp_err_t hym8563_read_datetime(hym8563_datetime_t *out);
esp_err_t hym8563_write_datetime(const hym8563_datetime_t *in);
esp_err_t hym8563_to_struct_tm(const hym8563_datetime_t *dt, struct tm *out);
esp_err_t hym8563_from_struct_tm(const struct tm *in, hym8563_datetime_t *out);
uint8_t hym8563_default_addr(void);

#ifdef __cplusplus
}
#endif
