#include "hym8563.h"

#include "board_io_expander.h"
#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>

static const char *TAG = "hym8563";

#define HYM8563_REG_CTRL1   0x00
#define HYM8563_REG_CTRL2   0x01
#define HYM8563_REG_SEC     0x02

#define HYM8563_CTRL1_STOP  0x20
#define HYM8563_SEC_VL      0x80

static i2c_master_dev_handle_t s_dev;

static uint8_t hym8563_bcd_to_dec(uint8_t bcd)
{
    return (uint8_t)(((bcd >> 4) * 10) + (bcd & 0x0F));
}

static uint8_t hym8563_dec_to_bcd(int val)
{
    if (val < 0) {
        val = 0;
    }
    return (uint8_t)(((val / 10) << 4) | (val % 10));
}

static esp_err_t hym8563_read_reg(uint8_t reg, uint8_t *data, size_t len)
{
    if (!board_tp_i2c_lock(40)) {
        return ESP_ERR_TIMEOUT;
    }
    /* Finite timeout — never block forever on shared TP bus. */
    esp_err_t err = i2c_master_transmit_receive(s_dev, &reg, 1, data, len, 50);
    board_tp_i2c_unlock();
    return err;
}

static esp_err_t hym8563_write_reg(uint8_t reg, const uint8_t *data, size_t len)
{
    uint8_t buf[16];
    if (len + 1U > sizeof(buf)) {
        return ESP_ERR_INVALID_SIZE;
    }
    buf[0] = reg;
    memcpy(buf + 1, data, len);
    if (!board_tp_i2c_lock(40)) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t err = i2c_master_transmit(s_dev, buf, len + 1U, 50);
    board_tp_i2c_unlock();
    return err;
}

esp_err_t hym8563_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");

    if (!board_tp_i2c_lock(80)) {
        return ESP_ERR_TIMEOUT;
    }
    esp_err_t err = i2c_master_probe(bus, addr_7bit, 100);
    board_tp_i2c_unlock();
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "probe 0x%02X: %s", addr_7bit, esp_err_to_name(err));
        return err;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        /* Shared TP I2C with GT911/ALS — match 100 kHz to reduce contention. */
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add device");

    uint8_t ctrl1 = 0;
    ESP_RETURN_ON_ERROR(hym8563_read_reg(HYM8563_REG_CTRL1, &ctrl1, 1), TAG, "read ctrl1");
    if (ctrl1 & HYM8563_CTRL1_STOP) {
        ctrl1 &= (uint8_t)~HYM8563_CTRL1_STOP;
        ESP_RETURN_ON_ERROR(hym8563_write_reg(HYM8563_REG_CTRL1, &ctrl1, 1), TAG, "clear STOP");
    }

    uint8_t ctrl2 = 0;
    if (hym8563_read_reg(HYM8563_REG_CTRL2, &ctrl2, 1) == ESP_OK && ctrl2 != 0) {
        const uint8_t clr = 0;
        (void)hym8563_write_reg(HYM8563_REG_CTRL2, &clr, 1);
    }

    ESP_LOGI(TAG, "ready @ 0x%02X", addr_7bit);
    return ESP_OK;
}

esp_err_t hym8563_read_datetime(hym8563_datetime_t *out)
{
    if (s_dev == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    uint8_t raw[7] = {0};
    /* Quiet fail: poll path must not ESP_LOGE every tick (stack + log flood). */
    esp_err_t err = hym8563_read_reg(HYM8563_REG_SEC, raw, sizeof(raw));
    if (err != ESP_OK) {
        return err;
    }

    memset(out, 0, sizeof(*out));
    out->voltage_low = (raw[0] & HYM8563_SEC_VL) != 0;
    out->sec = hym8563_bcd_to_dec(raw[0] & 0x7F);
    out->min = hym8563_bcd_to_dec(raw[1] & 0x7F);
    out->hour = hym8563_bcd_to_dec(raw[2] & 0x3F);
    out->mday = hym8563_bcd_to_dec(raw[3] & 0x3F);
    out->wday = hym8563_bcd_to_dec(raw[4] & 0x07);
    const uint8_t month_raw = raw[5];
    out->mon = hym8563_bcd_to_dec(month_raw & 0x1F);
    const int century = (month_raw & 0x80) ? 2000 : 1900;
    out->year = century + hym8563_bcd_to_dec(raw[6]);

    out->valid = !out->voltage_low && out->sec <= 59 && out->min <= 59 && out->hour <= 23 && out->mday >= 1 &&
                 out->mday <= 31 && out->mon >= 1 && out->mon <= 12;
    return ESP_OK;
}

esp_err_t hym8563_write_datetime(const hym8563_datetime_t *in)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(in != NULL, ESP_ERR_INVALID_ARG, TAG, "null in");

    uint8_t ctrl1 = 0;
    ESP_RETURN_ON_ERROR(hym8563_read_reg(HYM8563_REG_CTRL1, &ctrl1, 1), TAG, "read ctrl1");
    ctrl1 |= HYM8563_CTRL1_STOP;
    ESP_RETURN_ON_ERROR(hym8563_write_reg(HYM8563_REG_CTRL1, &ctrl1, 1), TAG, "set STOP");

    const int year2 = in->year % 100;
    uint8_t raw[7] = {
        hym8563_dec_to_bcd(in->sec),
        hym8563_dec_to_bcd(in->min),
        hym8563_dec_to_bcd(in->hour),
        hym8563_dec_to_bcd(in->mday),
        hym8563_dec_to_bcd(in->wday),
        (uint8_t)(hym8563_dec_to_bcd(in->mon) | ((in->year >= 2000) ? 0x80 : 0x00)),
        hym8563_dec_to_bcd(year2),
    };
    ESP_RETURN_ON_ERROR(hym8563_write_reg(HYM8563_REG_SEC, raw, sizeof(raw)), TAG, "write time");

    ctrl1 &= (uint8_t)~HYM8563_CTRL1_STOP;
    ESP_RETURN_ON_ERROR(hym8563_write_reg(HYM8563_REG_CTRL1, &ctrl1, 1), TAG, "clear STOP");
    return ESP_OK;
}

esp_err_t hym8563_to_struct_tm(const hym8563_datetime_t *dt, struct tm *out)
{
    ESP_RETURN_ON_FALSE(dt != NULL && out != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    memset(out, 0, sizeof(*out));
    out->tm_sec = dt->sec;
    out->tm_min = dt->min;
    out->tm_hour = dt->hour;
    out->tm_mday = dt->mday;
    out->tm_wday = dt->wday;
    out->tm_mon = dt->mon - 1;
    out->tm_year = dt->year - 1900;
    return ESP_OK;
}

esp_err_t hym8563_from_struct_tm(const struct tm *in, hym8563_datetime_t *out)
{
    ESP_RETURN_ON_FALSE(in != NULL && out != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    memset(out, 0, sizeof(*out));
    out->sec = in->tm_sec;
    out->min = in->tm_min;
    out->hour = in->tm_hour;
    out->mday = in->tm_mday;
    out->wday = in->tm_wday;
    out->mon = in->tm_mon + 1;
    out->year = in->tm_year + 1900;
    out->valid = true;
    return ESP_OK;
}

uint8_t hym8563_default_addr(void)
{
    return HYM8563_DEFAULT_ADDR;
}
