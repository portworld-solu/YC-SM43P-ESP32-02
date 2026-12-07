#include "ltr303.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "ltr303";

#define LTR_REG_CONTR     0x80
#define LTR_REG_PS_CONTR  0x81
#define LTR_REG_PS_LED    0x82
#define LTR_REG_PS_NPLS   0x83
#define LTR_REG_PS_RATE   0x84
#define LTR_REG_MEAS_RATE 0x85
#define LTR_REG_PART_ID   0x86
#define LTR_REG_DATA_CH1  0x88
#define LTR_REG_STATUS    0x8C
#define LTR_REG_PS_DATA   0x8D

static i2c_master_dev_handle_t s_dev;
static bool s_has_ps;

static esp_err_t ltr_write_reg(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 80);
}

static esp_err_t ltr_read_regs(uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, out, len, 80);
}

void ltr303_deinit(void)
{
    if (s_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    s_has_ps = false;
}

bool ltr303_has_ps(void)
{
    return s_has_ps && s_dev != NULL;
}

esp_err_t ltr303_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit, uint8_t *part_id_out)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");
    ltr303_deinit();

    esp_err_t err = i2c_master_probe(bus, addr_7bit, 80);
    if (err != ESP_OK) {
        return err;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add device");
    vTaskDelay(pdMS_TO_TICKS(5));

    uint8_t part = 0;
    err = ltr_read_regs(LTR_REG_PART_ID, &part, 1);
    if (err != ESP_OK) {
        vTaskDelay(pdMS_TO_TICKS(10));
        err = ltr_read_regs(LTR_REG_PART_ID, &part, 1);
    }
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "PART_ID read fail @0x%02X: %s", addr_7bit, esp_err_to_name(err));
        ltr303_deinit();
        return err;
    }
    if (part_id_out) {
        *part_id_out = part;
    }

    /* LTR-303/329 ≈ 0xA0; LTR-308 ≈ 0xB1; LTR-553/559 ALS+PS ≈ 0x92 */
    const bool ltr_als = ((part & 0xF0) == 0xA0) || (part == 0xB1);
    const bool ltr_ps = ((part & 0xF0) == 0x90) || (addr_7bit == LTR553_I2C_ADDR && part != 0);
    if (!ltr_als && !ltr_ps) {
        ESP_LOGW(TAG, "not LTR family PART_ID=0x%02X @0x%02X", part, addr_7bit);
        ltr303_deinit();
        return ESP_ERR_NOT_FOUND;
    }

    err = ltr_write_reg(LTR_REG_CONTR, 0x01); /* ALS active */
    if (err != ESP_OK) {
        ltr303_deinit();
        return err;
    }
    err = ltr_write_reg(LTR_REG_MEAS_RATE, 0x02);
    if (err != ESP_OK) {
        ltr303_deinit();
        return err;
    }

    if (ltr_ps) {
        (void)ltr_write_reg(LTR_REG_PS_LED, 0x6B);  /* 60 kHz, 50%, ~50 mA */
        (void)ltr_write_reg(LTR_REG_PS_NPLS, 0x08);
        (void)ltr_write_reg(LTR_REG_PS_RATE, 0x0A);
        err = ltr_write_reg(LTR_REG_PS_CONTR, 0x03); /* PS active */
        if (err == ESP_OK) {
            s_has_ps = true;
        }
    }

    vTaskDelay(pdMS_TO_TICKS(120));
    ESP_LOGI(TAG, "LTR ready @0x%02X part=0x%02X ps=%d", addr_7bit, part, s_has_ps ? 1 : 0);
    return ESP_OK;
}

esp_err_t ltr303_read_lux(float *lux, uint16_t *ch0, uint16_t *ch1, float *ir_ratio)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(lux != NULL, ESP_ERR_INVALID_ARG, TAG, "null");

    uint8_t st = 0;
    (void)ltr_read_regs(LTR_REG_STATUS, &st, 1);

    uint8_t raw[4] = {0};
    ESP_RETURN_ON_ERROR(ltr_read_regs(LTR_REG_DATA_CH1, raw, 4), TAG, "data");
    const uint16_t c1 = (uint16_t)raw[0] | ((uint16_t)raw[1] << 8);
    const uint16_t c0 = (uint16_t)raw[2] | ((uint16_t)raw[3] << 8);
    if (ch0) {
        *ch0 = c0;
    }
    if (ch1) {
        *ch1 = c1;
    }

    const float sum = (float)c0 + (float)c1;
    float ratio = (sum > 0.5f) ? ((float)c1 / sum) : 0.0f;
    if (ir_ratio) {
        *ir_ratio = ratio;
    }

    float lux_v;
    if (ratio < 0.45f) {
        lux_v = (1.7743f * (float)c0 + 1.1059f * (float)c1);
    } else if (ratio < 0.64f) {
        lux_v = (4.2785f * (float)c0 - 1.9548f * (float)c1);
    } else if (ratio < 0.85f) {
        lux_v = (0.5926f * (float)c0 + 0.1185f * (float)c1);
    } else {
        lux_v = 0.0f;
    }
    *lux = lux_v;
    return ESP_OK;
}

esp_err_t ltr303_read_ps(uint16_t *ps)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(ps != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    if (!s_has_ps) {
        *ps = 0;
        return ESP_ERR_NOT_SUPPORTED;
    }
    uint8_t raw[2] = {0};
    ESP_RETURN_ON_ERROR(ltr_read_regs(LTR_REG_PS_DATA, raw, 2), TAG, "ps");
    *ps = (uint16_t)raw[0] | ((uint16_t)(raw[1] & 0x07) << 8);
    return ESP_OK;
}
