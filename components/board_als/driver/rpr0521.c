#include "rpr0521.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "rpr0521";

#define RPR_REG_SYSTEM 0x40
#define RPR_REG_MODE   0x41
#define RPR_REG_ALS_PS 0x42
#define RPR_REG_PS_CTRL 0x43
#define RPR_REG_PS_DATA 0x44
#define RPR_REG_MAN_ID 0x92
#define RPR_MAN_ID_VAL 0xE0

static i2c_master_dev_handle_t s_dev;

static esp_err_t rpr_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 80);
}

static esp_err_t rpr_read(uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, out, len, 80);
}

void rpr0521_deinit(void)
{
    if (s_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
}

esp_err_t rpr0521_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");
    rpr0521_deinit();

    esp_err_t err = i2c_master_probe(bus, addr_7bit, 80);
    if (err != ESP_OK) {
        return err;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add");
    vTaskDelay(pdMS_TO_TICKS(5));

    (void)rpr_write(RPR_REG_SYSTEM, 0x80); /* SW reset */
    vTaskDelay(pdMS_TO_TICKS(12));

    uint8_t man = 0;
    err = rpr_read(RPR_REG_MAN_ID, &man, 1);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "MAN_ID read fail @0x%02X: %s", addr_7bit, esp_err_to_name(err));
        rpr0521_deinit();
        return err;
    }
    if (man != RPR_MAN_ID_VAL) {
        ESP_LOGW(TAG, "MAN_ID=0x%02X @0x%02X (expect 0xE0)", man, addr_7bit);
        rpr0521_deinit();
        return ESP_ERR_NOT_FOUND;
    }

    /* ALS 100 ms + PS 100 ms continuous. LED 50 mA, ALS gain x1 — 近距不易饱和。 */
    err = rpr_write(RPR_REG_MODE, 0x32);
    if (err != ESP_OK) {
        rpr0521_deinit();
        return err;
    }
    err = rpr_write(RPR_REG_ALS_PS, 0x01);
    if (err != ESP_OK) {
        rpr0521_deinit();
        return err;
    }
    err = rpr_write(RPR_REG_PS_CTRL, 0x00);
    if (err != ESP_OK) {
        rpr0521_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(120));

    ESP_LOGI(TAG, "RPR-0521 ready @0x%02X man=0x%02X", addr_7bit, man);
    return ESP_OK;
}

esp_err_t rpr0521_read(float *lux, uint16_t *als0, uint16_t *als1, uint16_t *ps)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(lux != NULL, ESP_ERR_INVALID_ARG, TAG, "null");

    uint8_t raw[6] = {0};
    ESP_RETURN_ON_ERROR(rpr_read(RPR_REG_PS_DATA, raw, sizeof(raw)), TAG, "data");

    const uint16_t ps_v = (uint16_t)raw[0] | ((uint16_t)(raw[1] & 0x0F) << 8);
    const uint16_t d0 = (uint16_t)raw[2] | ((uint16_t)raw[3] << 8);
    const uint16_t d1 = (uint16_t)raw[4] | ((uint16_t)raw[5] << 8);
    if (als0) {
        *als0 = d0;
    }
    if (als1) {
        *als1 = d1;
    }
    if (ps) {
        *ps = ps_v;
    }

    /* Rohm AN: ALSGAIN=x1, ALS time 100 ms */
    float lux_v = 0.0f;
    if (d0 > 0) {
        const float ratio = (float)d1 / (float)d0;
        if (ratio < 0.595f) {
            lux_v = 1.640f * (float)d0 - 0.097f * (float)d1;
        } else if (ratio < 1.015f) {
            lux_v = 1.281f * (float)d0 - 0.517f * (float)d1;
        } else if (ratio < 1.352f) {
            lux_v = 0.516f * (float)d0 - 0.126f * (float)d1;
        } else {
            lux_v = 0.0f;
        }
        if (lux_v < 0.0f) {
            lux_v = 0.0f;
        }
    }
    *lux = lux_v;
    return ESP_OK;
}
