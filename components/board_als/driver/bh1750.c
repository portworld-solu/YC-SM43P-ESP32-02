#include "bh1750.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "bh1750";

#define BH1750_POWER_ON   0x01
#define BH1750_RESET      0x07
#define BH1750_CONT_HRES  0x10

static i2c_master_dev_handle_t s_dev;

void bh1750_deinit(void)
{
    if (s_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
}

esp_err_t bh1750_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");
    bh1750_deinit();

    /* BH1750 只有 0x23 / 0x5C。0x24 是 STK 寄存器芯片，单字节命令会写坏 STATE。 */
    if (addr_7bit != BH1750_ADDR_L && addr_7bit != BH1750_ADDR_H) {
        return ESP_ERR_NOT_FOUND;
    }

    esp_err_t err = i2c_master_probe(bus, addr_7bit, 200);
    if (err != ESP_OK) {
        return err;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add");

    uint8_t cmd = BH1750_POWER_ON;
    err = i2c_master_transmit(s_dev, &cmd, 1, 200);
    if (err != ESP_OK) {
        bh1750_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    cmd = BH1750_RESET;
    (void)i2c_master_transmit(s_dev, &cmd, 1, 200);
    vTaskDelay(pdMS_TO_TICKS(10));
    cmd = BH1750_CONT_HRES;
    err = i2c_master_transmit(s_dev, &cmd, 1, 200);
    if (err != ESP_OK) {
        bh1750_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(180));
    ESP_LOGI(TAG, "BH1750 ready @0x%02X", addr_7bit);
    return ESP_OK;
}

esp_err_t bh1750_read_lux(float *lux)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL && lux != NULL, ESP_ERR_INVALID_STATE, TAG, "bad");
    uint8_t raw[2] = {0};
    ESP_RETURN_ON_ERROR(i2c_master_receive(s_dev, raw, 2, 200), TAG, "rx");
    const uint16_t v = ((uint16_t)raw[0] << 8) | raw[1];
    *lux = (float)v / 1.2f;
    return ESP_OK;
}
