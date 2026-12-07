#include "board_als.h"

#include "sdkconfig.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>

#if CONFIG_APP_ENABLE_ALS
#include "apds9930.h"
#include "bh1750.h"
#include "board_io_expander.h"
#include "driver/i2c_master.h"
#include "em30918.h"
#include "esp_io_expander.h"
#include "ltr303.h"
#include "rpr0521.h"
#include "stk3311.h"
#include "aht20.h"
#include "board_rtc.h"
#include "withthewind_board_lvgl_init.h"
#endif

static const char *TAG = "board_als";

#if CONFIG_APP_ENABLE_ALS
static bool s_ready;
static board_als_chip_t s_chip = BOARD_ALS_CHIP_NONE;
static uint8_t s_addr;
static uint8_t s_part_id;

static void als_bus_enter(void)
{
    /* Stop RTC/AHT20 → exclusive lock blocks GT911 → then touch ALS. */
    board_rtc_pause_i2c(true);
    aht20_pause_i2c(true);
    board_tp_i2c_exclusive_acquire();
    vTaskDelay(pdMS_TO_TICKS(8));
}

static void als_bus_leave(void)
{
    board_tp_i2c_exclusive_release();
    aht20_pause_i2c(false);
    board_rtc_pause_i2c(false);
}

static i2c_master_bus_handle_t als_bus(void)
{
    i2c_master_bus_handle_t bus = board_i2c_get_handle();
    if (bus == NULL) {
        bus = board_io_expander_get_i2c_bus();
    }
    return bus;
}

static bool als_chip_has_ps(board_als_chip_t chip)
{
    return chip == BOARD_ALS_CHIP_RPR0521 || chip == BOARD_ALS_CHIP_LTR553 ||
           chip == BOARD_ALS_CHIP_EM30918 || chip == BOARD_ALS_CHIP_STK3311 ||
           chip == BOARD_ALS_CHIP_APDS9930;
}

static void als_unbind(void)
{
    ltr303_deinit();
    bh1750_deinit();
    rpr0521_deinit();
    em30918_deinit();
    stk3311_deinit();
    apds9930_deinit();
    s_ready = false;
    s_chip = BOARD_ALS_CHIP_NONE;
    s_addr = 0;
    s_part_id = 0;
}

static void als_fill_derived(board_als_sample_t *out)
{
    if (out->chip == BOARD_ALS_CHIP_INT_ONLY) {
        out->lux_level = 0;
        snprintf(out->lux_bar, sizeof(out->lux_bar), "-------");
        /* INT 低通常=接近/遮挡，只给近/远两态，不当成 lux/cm。 */
        out->ir_dist_cm = out->int_high ? -1.0f : 8.0f;
        return;
    }
    out->lux_level = board_als_lux_to_level(out->lux, out->lux_bar, sizeof(out->lux_bar));
    /* 假数（ctrl 拼接）不估距离；raw ch0/ps 仍保留在 sample 里供对照 */
    if (out->adc_ok && als_chip_has_ps(out->chip)) {
        out->ir_dist_cm = board_als_estimate_ir_dist_from_ps(out->ps);
    } else {
        out->ir_dist_cm = -1.0f;
        if (!out->adc_ok) {
            out->lux_level = 0;
            snprintf(out->lux_bar, sizeof(out->lux_bar), "-------");
        }
    }
}

static bool als_addr_reserved(uint8_t addr)
{
    /* GT911 0x5D/0x14、NCA9555 0x20、HYM8563 0x51 — 同总线对照，不是 Light FPC。 */
    /* 0x50：RTC 模组上常见 24Cxx EEPROM，不是光感。 */
    return addr == 0x14 || addr == 0x5D || addr == 0x20 || addr == 0x50 || addr == 0x51;
}

static uint8_t als_read_port1(void)
{
    esp_io_expander_handle_t io = board_io_expander_get();
    if (io == NULL) {
        return 0;
    }
    uint32_t lv = 0;
    if (esp_io_expander_get_level(io, 0xFF00, &lv) != ESP_OK) {
        return 0;
    }
    return (uint8_t)((lv >> 8) & 0xFF);
}

/* NCA9555 无内部上拉：把 P1.6 短暂改成推挽，确认焊盘能否被驱动。 */
static void als_light_int_pad_test(void)
{
    esp_io_expander_handle_t io = board_io_expander_get();
    if (io == NULL) {
        return;
    }
    const uint32_t pin = (uint32_t)BOARD_IO_EXP_LIGHT_INT;
    uint32_t idle = 0;
    uint32_t lo = 0xFF;
    uint32_t hi = 0;
    (void)esp_io_expander_get_level(io, pin, &idle);
    (void)esp_io_expander_set_dir(io, pin, IO_EXPANDER_OUTPUT);
    (void)esp_io_expander_set_level(io, pin, 0);
    vTaskDelay(pdMS_TO_TICKS(2));
    (void)esp_io_expander_get_level(io, pin, &lo);
    (void)esp_io_expander_set_level(io, pin, 1);
    vTaskDelay(pdMS_TO_TICKS(2));
    (void)esp_io_expander_get_level(io, pin, &hi);
    (void)esp_io_expander_set_dir(io, pin, IO_EXPANDER_INPUT);
    vTaskDelay(pdMS_TO_TICKS(2));
    uint32_t back = 0;
    (void)esp_io_expander_get_level(io, pin, &back);
    const bool drive_ok = ((lo & pin) == 0) && ((hi & pin) != 0);
    ESP_LOGI(TAG,
             "NCA9555 P1.6 pad idle=%d drive0=%d drive1=%d back_in=%d %s (no internal pull-up)",
             (idle & pin) != 0, (lo & pin) != 0, (hi & pin) != 0, (back & pin) != 0,
             drive_ok ? "PAD_OK" : "PAD_FAIL");
    if (!drive_ok) {
        ESP_LOGW(TAG, "P1.6 cannot be driven — net shorted or not NCA9555 P1.6");
    } else if ((back & pin) != 0) {
        ESP_LOGI(TAG, "P1.6 input stays high: ALS INT not asserted (open-drain idle or NC)");
    }
}

static int als_dump_ids(i2c_master_bus_handle_t bus, uint8_t addr)
{
    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr,
        .scl_speed_hz = 100000,
    };
    i2c_master_dev_handle_t dev = NULL;
    if (i2c_master_bus_add_device(bus, &cfg, &dev) != ESP_OK) {
        return 0;
    }
    int hits = 0;
    static const uint8_t regs[] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x08, 0x09, 0x0A,
                                   0x0B, 0x0F, 0x10, 0x11, 0x12, 0x14, 0x86, 0x92};
    for (size_t i = 0; i < sizeof(regs); i++) {
        uint8_t v = 0;
        uint8_t r = regs[i];
        if (i2c_master_transmit_receive(dev, &r, 1, &v, 1, 40) == ESP_OK) {
            ESP_LOGI(TAG, "  id @0x%02X[%02X]=0x%02X", addr, r, v);
            hits++;
        }
    }
    (void)i2c_master_bus_rm_device(dev);
    return hits;
}

static void als_census(i2c_master_bus_handle_t bus, board_als_scan_t *out)
{
    memset(out, 0, sizeof(*out));
    out->port1 = als_read_port1();
    out->int_high = (out->port1 & 0x40) != 0;

    char known_txt[48] = {0};
    char extra_txt[48] = {0};
    char *kp = known_txt;
    size_t krem = sizeof(known_txt);
    char *ep = extra_txt;
    size_t erem = sizeof(extra_txt);

    /* 固定顺序，禁止 0x08–0x77 空地址探测（超时会把后面的 0x51/0x5D 打成 NAK）。 */
    static const uint8_t k_order[] = {
        0x20, 0x51, 0x5D, /* NCA9555 → RTC → GT911 */
        0x24,             /* 本板 Light */
        0x29, 0x39, 0x49, 0x38, 0x23, 0x48, 0x5C,
    };
    ESP_LOGI(TAG, "bus order: NCA9555,RTC,GT911,ALS then other ALS addrs");
    for (size_t ai = 0; ai < sizeof(k_order); ai++) {
        const uint8_t addr = k_order[ai];
        /* Light@0x24 偶发与 GT911 争用丢 ACK：多试几次、超时放宽 */
        const int tries = (addr == 0x24) ? 4 : 2;
        const int to_ms = (addr == 0x24) ? 80 : 40;
        bool ack = false;
        for (int t = 0; t < tries; t++) {
            vTaskDelay(pdMS_TO_TICKS(addr == 0x24 ? 8 : 4));
            if (i2c_master_probe(bus, addr, to_ms) == ESP_OK) {
                ack = true;
                break;
            }
        }
        if (!ack) {
            continue;
        }
        if (als_addr_reserved(addr)) {
            if (out->known_n < sizeof(out->known)) {
                out->known[out->known_n++] = addr;
            }
            int n = snprintf(kp, krem, "%s0x%02X", known_txt[0] ? "," : "", addr);
            if (n > 0 && (size_t)n < krem) {
                kp += n;
                krem -= (size_t)n;
            }
            ESP_LOGI(TAG, "census known @0x%02X", addr);
        } else {
            ESP_LOGI(TAG, "census extra @0x%02X (ALS candidate)", addr);
            if (als_dump_ids(bus, addr) == 0) {
                ESP_LOGD(TAG, "ghost ACK @0x%02X (no reg)", addr);
                continue;
            }
            vTaskDelay(pdMS_TO_TICKS(8)); /* STK 转完寄存器指针后再扫后续地址 */
            if (out->extra_n < sizeof(out->extra)) {
                out->extra[out->extra_n++] = addr;
            }
            if (out->count < sizeof(out->addrs)) {
                out->addrs[out->count++] = addr;
            }
            int n = snprintf(ep, erem, "%s0x%02X", extra_txt[0] ? "," : "", addr);
            if (n > 0 && (size_t)n < erem) {
                ep += n;
                erem -= (size_t)n;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(2));
    }

    snprintf(out->summary, sizeof(out->summary), "对照 %s | 未知 %s | INT=%d P1=0x%02X",
             known_txt[0] ? known_txt : "无", extra_txt[0] ? extra_txt : "无",
             out->int_high ? 1 : 0, out->port1);
    ESP_LOGI(TAG, "%s", out->summary);
}

static bool als_try_bind_addr(i2c_master_bus_handle_t bus, uint8_t addr)
{
    uint8_t part = 0;

    /* WithTheWind Light FPC：EM30918 @0x24。必须先于 STK，否则会被 STK 折叠镜像误绑。 */
    if (em30918_init(bus, addr) == ESP_OK) {
        s_chip = BOARD_ALS_CHIP_EM30918;
        s_addr = addr;
        s_part_id = em30918_pid();
        s_ready = true;
        ESP_LOGI(TAG, "bound EM30918 @0x%02X PID=0x%02X", addr, s_part_id);
        return true;
    }
    em30918_deinit();

    /* 0x24 已确认走 EM 族；失败后再试 STK。APDS 会误写坏 0x24 控制区，跳过。 */
    if (addr == 0x24) {
        if (stk3311_init(bus, addr) == ESP_OK) {
            s_chip = BOARD_ALS_CHIP_STK3311;
            s_addr = addr;
            s_part_id = stk3311_pdtid();
            s_ready = true;
            ESP_LOGI(TAG, "bound STK331x @0x%02X PDTID=0x%02X adc=%d", addr, s_part_id,
                     (int)stk3311_has_adc());
            return true;
        }
        stk3311_deinit();
        ESP_LOGW(TAG, "0x24 EM/STK map failed; skip APDS/BH1750");
        return false;
    }

    if (stk3311_init(bus, addr) == ESP_OK) {
        s_chip = BOARD_ALS_CHIP_STK3311;
        s_addr = addr;
        s_part_id = stk3311_pdtid();
        s_ready = true;
        ESP_LOGI(TAG, "bound STK331x @0x%02X PDTID=0x%02X adc=%d", addr, s_part_id,
                 (int)stk3311_has_adc());
        return true;
    }
    stk3311_deinit();

    if (apds9930_init(bus, addr) == ESP_OK) {
        s_chip = BOARD_ALS_CHIP_APDS9930;
        s_addr = addr;
        s_part_id = apds9930_id();
        s_ready = true;
        ESP_LOGI(TAG, "bound APDS/TMD @0x%02X id=0x%02X", addr, s_part_id);
        return true;
    }
    apds9930_deinit();

    if (rpr0521_init(bus, addr) == ESP_OK) {
        s_chip = BOARD_ALS_CHIP_RPR0521;
        s_addr = addr;
        s_part_id = 0xE0;
        s_ready = true;
        ESP_LOGI(TAG, "bound RPR-0521 @0x%02X", addr);
        return true;
    }
    rpr0521_deinit();

    if (ltr303_init(bus, addr, &part) == ESP_OK) {
        s_addr = addr;
        s_part_id = part;
        s_chip = ltr303_has_ps() ? BOARD_ALS_CHIP_LTR553 : BOARD_ALS_CHIP_LTR303;
        s_ready = true;
        ESP_LOGI(TAG, "bound LTR @0x%02X part=0x%02X", addr, part);
        return true;
    }
    ltr303_deinit();

    if (bh1750_init(bus, addr) == ESP_OK) {
        float lux = 0;
        if (bh1750_read_lux(&lux) == ESP_OK) {
            s_chip = BOARD_ALS_CHIP_BH1750;
            s_addr = addr;
            s_ready = true;
            ESP_LOGI(TAG, "bound BH1750 @0x%02X", addr);
            return true;
        }
        bh1750_deinit();
    }
    return false;
}

static void als_boot_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1600));
    esp_err_t err = board_als_probe();
    ESP_LOGI(TAG, "boot probe: %s chip=%d", esp_err_to_name(err), (int)s_chip);
    vTaskDelete(NULL);
}
#endif

uint8_t board_als_lux_to_level(float lux, char *bar, size_t bar_len)
{
    /* 室内 7 档：夜灯→窗边。阈值按常见 ALS 读数校对。 */
    static const float thr[BOARD_ALS_LUX_LEVELS] = {8.f, 25.f, 60.f, 150.f, 350.f, 800.f, 1e9f};
    uint8_t lvl = BOARD_ALS_LUX_LEVELS;
    for (uint8_t i = 0; i < BOARD_ALS_LUX_LEVELS; i++) {
        if (lux < thr[i]) {
            lvl = (uint8_t)(i + 1);
            break;
        }
    }
    if (bar != NULL && bar_len > 0) {
        size_t n = bar_len - 1;
        if (n > BOARD_ALS_LUX_LEVELS) {
            n = BOARD_ALS_LUX_LEVELS;
        }
        for (size_t i = 0; i < n; i++) {
            bar[i] = (i < (size_t)lvl) ? '#' : '-';
        }
        bar[n] = '\0';
    }
    return lvl;
}

float board_als_estimate_ir_dist_cm(float ir_ratio, uint16_t ch1)
{
    float r = ir_ratio;
    if (r < 0.0f) {
        r = 0.0f;
    }
    if (r > 1.0f) {
        r = 1.0f;
    }
    float dist = 50.0f - r * 42.0f;
    if (ch1 > 800) {
        dist -= 8.0f;
    } else if (ch1 > 300) {
        dist -= 4.0f;
    }
    if (dist < 5.0f) {
        dist = 5.0f;
    }
    if (dist > 50.0f) {
        dist = 50.0f;
    }
    return dist;
}

float board_als_estimate_ir_dist_from_ps(uint16_t ps)
{
    /* EM30918 长距 8bit：弱反射仍要落到 ≥50cm，只有明显靠近才缩短。
     * ps 0..8 → 80..50cm；9..48 → 50..20cm；更高 → 近距。 */
    if (ps <= 8) {
        return 80.0f - (float)ps * 3.75f; /* 8 → 50cm */
    }
    if (ps <= 48) {
        return 50.0f - ((float)(ps - 8) * 30.0f / 40.0f); /* 48 → 20cm */
    }
    if (ps <= 160) {
        return 20.0f - ((float)(ps - 48) * 12.0f / 112.0f); /* 160 → 8cm */
    }
    float d = 8.0f - ((float)(ps - 160) * 5.0f / 95.0f);
    if (d < 3.0f) {
        d = 3.0f;
    }
    return d;
}

esp_err_t board_als_scan_bus(board_als_scan_t *out)
{
    ESP_RETURN_ON_FALSE(out != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    memset(out, 0, sizeof(*out));
#if !CONFIG_APP_ENABLE_ALS
    return ESP_ERR_NOT_SUPPORTED;
#else
    i2c_master_bus_handle_t bus = als_bus();
    if (bus == NULL) {
        snprintf(out->summary, sizeof(out->summary), "无 I2C");
        return ESP_ERR_INVALID_STATE;
    }

    als_bus_enter();
    als_census(bus, out);
    als_bus_leave();

    if (out->known_n == 0) {
        return ESP_ERR_INVALID_STATE;
    }
    return (out->extra_n > 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
#endif
}

esp_err_t board_als_probe(void)
{
#if !CONFIG_APP_ENABLE_ALS
    return ESP_ERR_NOT_SUPPORTED;
#else
    i2c_master_bus_handle_t bus = als_bus();
    if (bus == NULL) {
        return ESP_ERR_INVALID_STATE;
    }

    als_bus_enter();
    als_unbind();
    als_light_int_pad_test();

    board_als_scan_t census = {0};
    als_census(bus, &census);

    for (uint8_t i = 0; i < census.extra_n; i++) {
        if (als_try_bind_addr(bus, census.extra[i])) {
            als_bus_leave();
            return ESP_OK;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    /* census 漏掉 0x24 时仍直绑（启动竞态常见） */
    for (int t = 0; t < 3; t++) {
        vTaskDelay(pdMS_TO_TICKS(40));
        if (i2c_master_probe(bus, 0x24, 80) != ESP_OK) {
            continue;
        }
        ESP_LOGW(TAG, "census missed 0x24; direct bind try %d", t + 1);
        if (als_try_bind_addr(bus, 0x24)) {
            als_bus_leave();
            return ESP_OK;
        }
        em30918_deinit();
        stk3311_deinit();
    }

    /* 无 I2C 光感：仍可读 P1.6，但 INT 在芯片未初始化时通常一直为高。 */
    if (board_io_expander_get() != NULL) {
        s_chip = BOARD_ALS_CHIP_INT_ONLY;
        s_ready = true;
        als_bus_leave();
        ESP_LOGW(TAG, "no extra I2C slave on TP bus → INT-only P1=0x%02X", census.port1);
        return ESP_ERR_NOT_FOUND;
    }

    als_bus_leave();
    return ESP_ERR_NOT_FOUND;
#endif
}

esp_err_t board_als_init(void)
{
#if !CONFIG_APP_ENABLE_ALS
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (s_ready) {
        return ESP_OK;
    }
    if (xTaskCreate(als_boot_task, "als_boot", 5120, NULL, 3, NULL) != pdPASS) {
        return board_als_probe();
    }
    ESP_LOGI(TAG, "boot probe scheduled");
    return ESP_OK;
#endif
}

bool board_als_ready(void)
{
#if CONFIG_APP_ENABLE_ALS
    return s_ready;
#else
    return false;
#endif
}

board_als_chip_t board_als_chip(void)
{
#if CONFIG_APP_ENABLE_ALS
    return s_chip;
#else
    return BOARD_ALS_CHIP_NONE;
#endif
}

uint8_t board_als_addr(void)
{
#if CONFIG_APP_ENABLE_ALS
    return s_addr;
#else
    return 0;
#endif
}

uint8_t board_als_part_id(void)
{
#if CONFIG_APP_ENABLE_ALS
    return s_part_id;
#else
    return 0;
#endif
}

bool board_als_int_high(void)
{
#if CONFIG_APP_ENABLE_ALS
    if (board_io_expander_get() == NULL) {
        return false;
    }
    als_bus_enter();
    const bool hi = board_io_expander_light_int_high();
    als_bus_leave();
    return hi;
#else
    return false;
#endif
}

esp_err_t board_als_read(board_als_sample_t *out)
{
    ESP_RETURN_ON_FALSE(out != NULL, ESP_ERR_INVALID_ARG, TAG, "null");
    memset(out, 0, sizeof(*out));
#if !CONFIG_APP_ENABLE_ALS
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (!s_ready) {
        ESP_RETURN_ON_ERROR(board_als_probe(), TAG, "probe");
    }

    out->ready = true;
    out->chip = s_chip;
    out->addr_7bit = s_addr;
    out->part_id = s_part_id;
    out->ir_ratio = -1.0f;
    out->ir_dist_cm = -1.0f;
    out->adc_ok = false;

    if (s_chip == BOARD_ALS_CHIP_INT_ONLY) {
        snprintf(out->part, sizeof(out->part), "INT-only");
        als_bus_enter();
        out->int_high = board_io_expander_light_int_high();
        als_bus_leave();
        out->lux = 0.0f;
        out->adc_ok = false;
        als_fill_derived(out);
        return ESP_OK;
    }

    als_bus_enter();
    esp_err_t err = ESP_ERR_INVALID_STATE;
    if (s_chip == BOARD_ALS_CHIP_LTR303 || s_chip == BOARD_ALS_CHIP_LTR553) {
        snprintf(out->part, sizeof(out->part), s_chip == BOARD_ALS_CHIP_LTR553 ? "LTR-553" : "LTR-303");
        err = ltr303_read_lux(&out->lux, &out->ch0, &out->ch1, &out->ir_ratio);
        if (err == ESP_OK && ltr303_has_ps()) {
            (void)ltr303_read_ps(&out->ps);
        }
        out->adc_ok = (err == ESP_OK);
    } else if (s_chip == BOARD_ALS_CHIP_RPR0521) {
        snprintf(out->part, sizeof(out->part), "RPR-0521");
        err = rpr0521_read(&out->lux, &out->ch0, &out->ch1, &out->ps);
        if (err == ESP_OK && (out->ch0 + out->ch1) > 0) {
            out->ir_ratio = (float)out->ch1 / (float)(out->ch0 + out->ch1);
        }
        out->adc_ok = (err == ESP_OK);
    } else if (s_chip == BOARD_ALS_CHIP_EM30918) {
        snprintf(out->part, sizeof(out->part), "EM30918");
        err = em30918_read(&out->lux, &out->ch0, &out->ch1, &out->ps);
        out->adc_ok = (err == ESP_OK);
    } else if (s_chip == BOARD_ALS_CHIP_STK3311) {
        err = stk3311_read(&out->lux, &out->ch0, &out->ch1, &out->ps);
        out->adc_ok = stk3311_has_adc();
        if (out->adc_ok) {
            snprintf(out->part, sizeof(out->part), "STK331x");
        } else if (stk3311_led_ok()) {
            snprintf(out->part, sizeof(out->part), "STK无真数");
        } else {
            snprintf(out->part, sizeof(out->part), "STK无ADC");
        }
        if (err == ESP_OK && out->adc_ok && (out->ch0 + out->ch1) > 0) {
            out->ir_ratio = (float)out->ch1 / (float)(out->ch0 + out->ch1);
        }
    } else if (s_chip == BOARD_ALS_CHIP_APDS9930) {
        snprintf(out->part, sizeof(out->part), "APDS/TMD");
        err = apds9930_read(&out->lux, &out->ch0, &out->ch1, &out->ps);
        if (err == ESP_OK && (out->ch0 + out->ch1) > 0) {
            out->ir_ratio = (float)out->ch1 / (float)(out->ch0 + out->ch1);
        }
        out->adc_ok = (err == ESP_OK);
    } else if (s_chip == BOARD_ALS_CHIP_BH1750) {
        snprintf(out->part, sizeof(out->part), "BH1750");
        err = bh1750_read_lux(&out->lux);
        out->ch0 = (uint16_t)out->lux;
        out->adc_ok = (err == ESP_OK);
    }
    out->int_high = board_io_expander_light_int_high();
    als_bus_leave();

    if (err != ESP_OK) {
        return err;
    }
    als_fill_derived(out);
    ESP_LOGD(TAG, "lux=%.1f lvl=%u ch0=%u ch1=%u ps=%u dist=%.0f INT=%d", (double)out->lux,
             (unsigned)out->lux_level, (unsigned)out->ch0, (unsigned)out->ch1, (unsigned)out->ps,
             (double)out->ir_dist_cm, out->int_high ? 1 : 0);
    return ESP_OK;
#endif
}

esp_err_t board_als_int_toggle_test(uint32_t sample_ms, int *flips_out)
{
#if !CONFIG_APP_ENABLE_ALS
    (void)sample_ms;
    if (flips_out) {
        *flips_out = 0;
    }
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (board_io_expander_get() == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (sample_ms < 200) {
        sample_ms = 200;
    }
    als_bus_enter();
    bool prev = board_io_expander_light_int_high();
    int flips = 0;
    const TickType_t deadline = xTaskGetTickCount() + pdMS_TO_TICKS(sample_ms);
    while (xTaskGetTickCount() < deadline) {
        const bool now = board_io_expander_light_int_high();
        if (now != prev) {
            flips++;
            prev = now;
        }
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    als_bus_leave();
    if (flips_out) {
        *flips_out = flips;
    }
    return (flips > 0) ? ESP_OK : ESP_ERR_NOT_FOUND;
#endif
}

esp_err_t board_als_proximity_arm(bool enable)
{
#if !CONFIG_APP_ENABLE_ALS
    (void)enable;
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (!s_ready) {
        ESP_RETURN_ON_ERROR(board_als_probe(), TAG, "probe");
    }
    als_bus_enter();
    esp_err_t err = ESP_OK;
    if (s_chip == BOARD_ALS_CHIP_EM30918) {
        err = em30918_proximity_arm(enable);
    } else if (s_chip == BOARD_ALS_CHIP_STK3311) {
        err = stk3311_proximity_arm(enable);
    }
    als_bus_leave();
    return err;
#endif
}

esp_err_t board_als_ir_blink(int pulses)
{
#if !CONFIG_APP_ENABLE_ALS
    (void)pulses;
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (!s_ready) {
        ESP_RETURN_ON_ERROR(board_als_probe(), TAG, "probe");
    }
    if (s_chip != BOARD_ALS_CHIP_STK3311) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    als_bus_enter();
    esp_err_t err = stk3311_ir_blink(pulses);
    als_bus_leave();
    return err;
#endif
}

esp_err_t board_als_ir_flash_visible(uint32_t duration_ms)
{
#if !CONFIG_APP_ENABLE_ALS
    (void)duration_ms;
    return ESP_ERR_NOT_SUPPORTED;
#else
    if (!s_ready) {
        ESP_RETURN_ON_ERROR(board_als_probe(), TAG, "probe");
    }
    if (s_chip != BOARD_ALS_CHIP_STK3311) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    als_bus_enter();
    esp_err_t err = stk3311_ir_flash_visible(duration_ms);
    als_bus_leave();
    return err;
#endif
}

