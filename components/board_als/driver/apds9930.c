#include "apds9930.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "apds9930";

#define APDS_CMD       0xA0 /* CMD | auto-increment */
#define APDS_ENABLE    0x00
#define APDS_ATIME     0x01
#define APDS_PTIME     0x02
#define APDS_WTIME     0x03
#define APDS_PPULSE    0x0E
#define APDS_CONTROL   0x0F
#define APDS_ID        0x12
#define APDS_STATUS    0x13
#define APDS_CDATA     0x14

static i2c_master_dev_handle_t s_dev;
static uint8_t s_id;

static bool apds_id_ok(uint8_t id)
{
    return id == 0x39 || id == 0x29 || id == 0x20 || id == 0x30 || id == 0x31;
}

static esp_err_t apds_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {(uint8_t)(APDS_CMD | (reg & 0x1F)), val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 80);
}

static esp_err_t apds_read(uint8_t reg, uint8_t *out, size_t len)
{
    uint8_t cmd = (uint8_t)(APDS_CMD | (reg & 0x1F));
    return i2c_master_transmit_receive(s_dev, &cmd, 1, out, len, 80);
}

void apds9930_deinit(void)
{
    if (s_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    s_id = 0;
}

uint8_t apds9930_id(void)
{
    return s_id;
}

esp_err_t apds9930_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");
    apds9930_deinit();

    /* 只有 0x29/0x39/0x49。0x24 上读 0x12 会得到 STK 的 ALSCTRL（0x31），不能当 ID。 */
    if (addr_7bit != 0x29 && addr_7bit != 0x39 && addr_7bit != 0x49) {
        return ESP_ERR_NOT_FOUND;
    }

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

    uint8_t id = 0;
    err = apds_read(APDS_ID, &id, 1);
    if (err != ESP_OK) {
        apds9930_deinit();
        return err;
    }
    if (!apds_id_ok(id)) {
        ESP_LOGW(TAG, "ID=0x%02X @0x%02X not APDS/TMD", id, addr_7bit);
        apds9930_deinit();
        return ESP_ERR_NOT_FOUND;
    }
    s_id = id;

    /* Datasheet: PON 之后等 2.7 ms，再开 AEN/PEN。 */
    err = apds_write(APDS_ENABLE, 0x00);
    if (err != ESP_OK) {
        apds9930_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(4));
    err = apds_write(APDS_ENABLE, 0x01);
    if (err != ESP_OK) {
        apds9930_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(12));

    (void)apds_write(APDS_ATIME, 0xDB);  /* ~101 ms */
    (void)apds_write(APDS_PTIME, 0xFF);  /* 2.7 ms */
    (void)apds_write(APDS_WTIME, 0xFF);
    (void)apds_write(APDS_PPULSE, 0x04); /* 4 pulses，近距少饱和 */
    /* PDRIVE 50 mA, PDIODE=CH1, PGAIN x1, AGAIN x1 */
    (void)apds_write(APDS_CONTROL, 0x60);
    err = apds_write(APDS_ENABLE, 0x07); /* PON | AEN | PEN */
    if (err != ESP_OK) {
        apds9930_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(150));
    ESP_LOGI(TAG, "APDS/TMD ready @0x%02X id=0x%02X", addr_7bit, id);
    return ESP_OK;
}

esp_err_t apds9930_read(float *lux, uint16_t *ch0, uint16_t *ch1, uint16_t *ps)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(lux != NULL, ESP_ERR_INVALID_ARG, TAG, "null");

    uint8_t st = 0;
    (void)apds_read(APDS_STATUS, &st, 1);

    uint8_t raw[6] = {0};
    ESP_RETURN_ON_ERROR(apds_read(APDS_CDATA, raw, sizeof(raw)), TAG, "data");
    const uint16_t c0 = (uint16_t)raw[0] | ((uint16_t)raw[1] << 8);
    const uint16_t c1 = (uint16_t)raw[2] | ((uint16_t)raw[3] << 8);
    const uint16_t ps_v = ((uint16_t)raw[4] | ((uint16_t)raw[5] << 8)) & 0x03FF;
    if (ch0) {
        *ch0 = c0;
    }
    if (ch1) {
        *ch1 = c1;
    }
    if (ps) {
        *ps = ps_v;
    }

    /* Avago/TMD2772：AGAIN x1, ATIME 101 ms, DF=52, GA≈0.49 */
    float lux_v = 0.0f;
    if (c0 > 0 && c0 < 65535) {
        const float iac1 = (float)c0 - 1.862f * (float)c1;
        const float iac2 = 0.746f * (float)c0 - 1.291f * (float)c1;
        float iac = (iac1 > iac2) ? iac1 : iac2;
        if (iac < 0.0f) {
            iac = 0.0f;
        }
        lux_v = iac * (0.49f * 52.0f / 101.0f);
    }
    *lux = lux_v;
    ESP_LOGD(TAG, "st=0x%02X ch0=%u ch1=%u ps=%u lux=%.1f", st, (unsigned)c0, (unsigned)c1,
             (unsigned)ps_v, (double)lux_v);
    return ESP_OK;
}
