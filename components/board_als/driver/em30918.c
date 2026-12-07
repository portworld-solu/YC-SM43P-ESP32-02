#include "em30918.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "em30918";

/*
 * EM30918 / EM3071x（参考 ls_em30918 / Rockchip ps_em3071x）
 * 7bit 地址实测 0x24（手册偶写 0x48 = 0x24<<1 写地址）。
 * 本片寄存器解码仅低 4bit：0x28≡0x08、0x29≡0x09、0x10≡0x00。
 *
 * CONFIG(0x01) 位场（与 ISL29043 / Everlight 同族）：
 *   [7] PS_EN  [6:4] PS_SLP  [3] IRDR  [2] ALS_EN  [1] ALS_RANGE  [0] ALSIR_MODE
 * 参考光感驱动强制 ctrl |= 0x06（ALS_EN + 高量程）。
 */
#define REG_PID     0x00
#define REG_CONFIG  0x01
#define REG_INT     0x02
#define REG_PS_LT   0x03
#define REG_PS_HT   0x04
#define REG_PS_DATA 0x08
#define REG_ALS_L   0x09
#define REG_ALS_H   0x0A
#define REG_TEST1   0x0E
#define REG_PS_OFF  0x0F

#define CFG_ALS_EN     0x04
#define CFG_ALS_RANGE  0x02 /* 高量程，与参考 0x06 一致 */
#define CFG_IRDR       0x08
#define CFG_PS_EN      0x80
#define CFG_PS_SLP100  0x30 /* ~100ms */

/** 常态：仅 ALS（实测 cfg=0xBC 会把后续 ALS 读成 0） */
#define CFG_ALS_ONLY   (CFG_ALS_EN | CFG_ALS_RANGE) /* 0x06 */
/** 接近：PS+ALS + 220mA IR，覆盖 ≥50cm；offset 扫描防近距饱和 */
#define CFG_ALS_PS     (CFG_PS_EN | CFG_PS_SLP100 | CFG_IRDR | CFG_ALS_EN | CFG_ALS_RANGE) /* 0xBE */

/* 高量程经验系数；STREAM 曾见 raw≈3091 → ~600 lux */
#define LUX_PER_COUNT_HI 0.195f
#define LUX_PER_COUNT_LO 0.048f

static i2c_master_dev_handle_t s_dev;
static uint8_t s_pid;
static uint8_t s_cfg;
static uint8_t s_ps_offset;
static bool s_armed;
static uint8_t s_addr;

static esp_err_t em_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 80);
}

static esp_err_t em_read(uint8_t reg, uint8_t *out, size_t len)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, out, len, 80);
}

static void em_dump_map(const char *tag)
{
    uint8_t v[16] = {0};
    for (uint8_t r = 0; r < 16; r++) {
        (void)em_read(r, &v[r], 1);
    }
    ESP_LOGI(TAG,
             "%s @0x%02X map "
             "00=%02X 01=%02X 02=%02X 03=%02X 04=%02X 05=%02X 06=%02X 07=%02X "
             "08=%02X 09=%02X 0A=%02X 0B=%02X 0C=%02X 0D=%02X 0E=%02X 0F=%02X",
             tag, s_addr, v[0], v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10],
             v[11], v[12], v[13], v[14], v[15]);
}

/** VCSEL 串扰时 PS 常顶 0xFF；抬 offset 直到掉下来。 */
static uint8_t em_cal_ps_offset(void)
{
    uint8_t best = 0;
    for (uint16_t off = 0; off <= 200; off += 8) {
        (void)em_write(REG_PS_OFF, (uint8_t)off);
        vTaskDelay(pdMS_TO_TICKS(30));
        uint8_t ps = 0xFF;
        (void)em_read(REG_PS_DATA, &ps, 1);
        if (ps < 0xF0) {
            best = (uint8_t)off;
            ESP_LOGI(TAG, "PS offset=0x%02X → ps=%u", best, (unsigned)ps);
            return best;
        }
    }
    (void)em_write(REG_PS_OFF, 0x00);
    ESP_LOGW(TAG, "PS still saturated (0xFF) after offset sweep — 光学串扰/开孔遮挡?");
    return 0;
}

void em30918_deinit(void)
{
    if (s_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    s_pid = 0;
    s_cfg = 0;
    s_ps_offset = 0;
    s_armed = false;
    s_addr = 0;
}

bool em30918_ready(void)
{
    return s_dev != NULL;
}

uint8_t em30918_pid(void)
{
    return s_pid;
}

esp_err_t em30918_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");
    em30918_deinit();

    if (i2c_master_probe(bus, addr_7bit, 80) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add");
    s_addr = addr_7bit;
    vTaskDelay(pdMS_TO_TICKS(5));

    uint8_t pid = 0;
    esp_err_t err = em_read(REG_PID, &pid, 1);
    if (err != ESP_OK || pid == 0x00 || pid == 0xFF) {
        ESP_LOGW(TAG, "PID=0x%02X @0x%02X reject", pid, addr_7bit);
        em30918_deinit();
        return ESP_ERR_NOT_FOUND;
    }

    /* 与参考 sensor_init / als_init 一致 */
    (void)em_write(REG_CONFIG, 0x00);
    vTaskDelay(pdMS_TO_TICKS(5));
    (void)em_write(REG_TEST1, 0x00);
    (void)em_write(REG_PS_OFF, 0x00);
    (void)em_write(REG_INT, 0x00);
    (void)em_write(REG_PS_LT, 0x10);
    (void)em_write(REG_PS_HT, 0x60);

    err = em_write(REG_CONFIG, CFG_ALS_ONLY);
    if (err != ESP_OK) {
        em30918_deinit();
        return err;
    }
    vTaskDelay(pdMS_TO_TICKS(5));

    uint8_t cfg_rb = 0;
    if (em_read(REG_CONFIG, &cfg_rb, 1) != ESP_OK || (cfg_rb & CFG_ALS_EN) == 0) {
        ESP_LOGW(TAG, "CONFIG rb=0x%02X missing ALS_EN — not EM map", cfg_rb);
        em30918_deinit();
        return ESP_ERR_NOT_FOUND;
    }

    /* 等一帧 ALS（~100ms） */
    vTaskDelay(pdMS_TO_TICKS(120));

    uint8_t als_l = 0, als_h = 0, ps = 0;
    (void)em_read(REG_ALS_L, &als_l, 1);
    (void)em_read(REG_ALS_H, &als_h, 1);
    (void)em_read(REG_PS_DATA, &ps, 1);
    if (als_l == cfg_rb && als_h == cfg_rb) {
        ESP_LOGW(TAG, "ALS mirrors CONFIG — reject");
        em30918_deinit();
        return ESP_ERR_NOT_FOUND;
    }

    s_pid = pid;
    s_cfg = cfg_rb;
    s_armed = false;
    em_dump_map("init");

    const uint16_t als0 = (uint16_t)(((als_h & 0x0F) << 8) | als_l);
    ESP_LOGI(TAG,
             "EM30918 ready @0x%02X (7bit) PID=0x%02X cfg=0x%02X als_raw=%u ps=%u "
             "| addr OK: only Light ACK on bus; 0x48=8bit-write form",
             addr_7bit, pid, cfg_rb, (unsigned)als0, (unsigned)ps);
    return ESP_OK;
}

esp_err_t em30918_proximity_arm(bool enable)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");

    if (enable) {
        ESP_RETURN_ON_ERROR(em_write(REG_CONFIG, CFG_ALS_PS), TAG, "cfg");
        (void)em_write(REG_INT, 0x00);
        vTaskDelay(pdMS_TO_TICKS(40));
        s_ps_offset = em_cal_ps_offset();
        (void)em_write(REG_PS_OFF, s_ps_offset);
        (void)em_write(REG_INT, 0x00);
        vTaskDelay(pdMS_TO_TICKS(80));
        s_cfg = CFG_ALS_PS;
        s_armed = true;
        uint8_t ps = 0;
        (void)em_read(REG_PS_DATA, &ps, 1);
        ESP_LOGI(TAG, "proximity ARM cfg=0x%02X off=0x%02X ps=%u", s_cfg, s_ps_offset,
                 (unsigned)ps);
        em_dump_map("arm");
    } else {
        ESP_RETURN_ON_ERROR(em_write(REG_CONFIG, CFG_ALS_ONLY), TAG, "cfg");
        (void)em_write(REG_INT, 0x00);
        (void)em_write(REG_PS_OFF, s_ps_offset);
        s_cfg = CFG_ALS_ONLY;
        s_armed = false;
        vTaskDelay(pdMS_TO_TICKS(100)); /* ALS 恢复需一帧 */
        ESP_LOGI(TAG, "proximity DISARM → ALS-only cfg=0x%02X", s_cfg);
    }
    return ESP_OK;
}

esp_err_t em30918_read(float *lux, uint16_t *als, uint16_t *ir_unused, uint16_t *ps)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(lux != NULL, ESP_ERR_INVALID_ARG, TAG, "null");

    uint8_t als_l = 0, als_h = 0, ps_v = 0;
    ESP_RETURN_ON_ERROR(em_read(REG_ALS_L, &als_l, 1), TAG, "als_l");
    ESP_RETURN_ON_ERROR(em_read(REG_ALS_H, &als_h, 1), TAG, "als_h");
    ESP_RETURN_ON_ERROR(em_read(REG_PS_DATA, &ps_v, 1), TAG, "ps");

    /* ALS=0 且未 ARM：偶发读在转换间隙，再等一帧重读 */
    if (!s_armed && als_l == 0 && (als_h & 0x0F) == 0) {
        vTaskDelay(pdMS_TO_TICKS(100));
        (void)em_read(REG_ALS_L, &als_l, 1);
        (void)em_read(REG_ALS_H, &als_h, 1);
        (void)em_read(REG_PS_DATA, &ps_v, 1);
    }

    const uint16_t als_raw = (uint16_t)(((als_h & 0x0F) << 8) | als_l);
    if (als) {
        *als = als_raw;
    }
    if (ir_unused) {
        *ir_unused = 0;
    }
    if (ps) {
        *ps = ps_v;
    }

    const float scale = (s_cfg & CFG_ALS_RANGE) ? LUX_PER_COUNT_HI : LUX_PER_COUNT_LO;
    *lux = (float)als_raw * scale;
    return ESP_OK;
}
