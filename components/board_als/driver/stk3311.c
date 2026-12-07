#include "stk3311.h"

#include "esp_check.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdlib.h>

static const char *TAG = "stk3311";

#define STK_REG_STATE     0x00
#define STK_REG_PSCTRL    0x01
#define STK_REG_ALSCTRL   0x02
#define STK_REG_LEDCTRL   0x03
#define STK_REG_INT       0x04
#define STK_REG_WAIT      0x05
#define STK_REG_THDH1_PS  0x06
#define STK_REG_THDH2_PS  0x07
#define STK_REG_THDL1_PS  0x08
#define STK_REG_THDL2_PS  0x09
#define STK_REG_THDH1_ALS 0x0A
#define STK_REG_THDH2_ALS 0x0B
#define STK_REG_THDL1_ALS 0x0C
#define STK_REG_THDL2_ALS 0x0D
#define STK_REG_FLAG      0x10
#define STK_REG_DATA1_PS  0x11
#define STK_REG_DATA2_PS  0x12
#define STK_REG_DATA1_ALS 0x13
#define STK_REG_DATA2_ALS 0x14
#define STK_REG_DATA1_IR  0x17
#define STK_REG_DATA2_IR  0x18
#define STK_REG_PDTID     0x3E
#define STK_REG_SOFT_RST  0x80

#define STK_FLG_ALSDR     0x80
#define STK_FLG_PSDR      0x40
#define STK_FLG_IR_RDY    0x02

#define STK_PSCTRL_VAL    0x31
#define STK_ALSCTRL_VAL   0x39 /* 手册默认 GAIN x64 + IT≈95ms */
#define STK_LED_VAL       0xFF
#define STK_STATE_STANDBY 0x00
#define STK_STATE_ALS_PS  0x03
#define STK_STATE_PS_WAIT 0x05
#define STK_STATE_ALS_PS_WAIT 0x07 /* EN_WAIT|EN_ALS|EN_PS */
#define STK_ALS_IT_MS     100
#define STK_LUX_PER_LSB   0.027f

static i2c_master_dev_handle_t s_dev;
static uint8_t s_pid;
static bool s_adc_ok;
static bool s_led_ok;
static bool s_fold;
static bool s_seq_no_autoinc; /* 仅提示：不阻止单字节读 ADC */
static bool s_use_stop_read;  /* 写指针+STOP+读（部分模组 repeated-start 异常） */
static uint8_t s_log_left;
static uint8_t s_alsctrl_use = STK_ALSCTRL_VAL;
/* 若标准 0x11/0x13 折叠，hunt 到的替代数据窗（0=未找到，用手册地址） */
static uint8_t s_reg_ps = STK_REG_DATA1_PS;
static uint8_t s_reg_als = STK_REG_DATA1_ALS;
static uint8_t s_reg_ir = STK_REG_DATA1_IR;
static bool s_live_map;
static bool s_hunted;

static esp_err_t stk_write(uint8_t reg, uint8_t val)
{
    uint8_t buf[2] = {reg, val};
    return i2c_master_transmit(s_dev, buf, sizeof(buf), 100);
}

/** repeated-start：写寄存器指针后立即读 */
static esp_err_t stk_read_u8_rs(uint8_t reg, uint8_t *out)
{
    return i2c_master_transmit_receive(s_dev, &reg, 1, out, 1, 100);
}

/** STOP 分隔：先写指针，再单独读（兼容部分模组） */
static esp_err_t stk_read_u8_stop(uint8_t reg, uint8_t *out)
{
    esp_err_t err = i2c_master_transmit(s_dev, &reg, 1, 100);
    if (err != ESP_OK) {
        return err;
    }
    return i2c_master_receive(s_dev, out, 1, 100);
}

static esp_err_t stk_read_u8(uint8_t reg, uint8_t *out)
{
    if (s_use_stop_read) {
        return stk_read_u8_stop(reg, out);
    }
    return stk_read_u8_rs(reg, out);
}

static esp_err_t stk_read_u16_be(uint8_t reg_hi, uint16_t *out)
{
    uint8_t hi = 0;
    uint8_t lo = 0;
    esp_err_t err = stk_read_u8(reg_hi, &hi);
    if (err != ESP_OK) {
        return err;
    }
    err = stk_read_u8((uint8_t)(reg_hi + 1), &lo);
    if (err != ESP_OK) {
        return err;
    }
    *out = ((uint16_t)hi << 8) | lo;
    return ESP_OK;
}

static void stk_dump_data_window(const char *tag)
{
    uint8_t st = 0;
    uint8_t flag = 0;
    uint8_t b[8] = {0};
    (void)stk_read_u8(STK_REG_STATE, &st);
    (void)stk_read_u8(STK_REG_FLAG, &flag);
    for (int i = 0; i < 5; i++) {
        (void)stk_read_u8((uint8_t)(STK_REG_FLAG + i), &b[i]);
    }
    (void)stk_read_u8(STK_REG_DATA1_IR, &b[5]);
    (void)stk_read_u8(STK_REG_DATA2_IR, &b[6]);
    ESP_LOGI(TAG, "%s stop=%d STATE=%02X FLAG=%02X data %02X %02X %02X %02X %02X ir=%02X%02X",
             tag, (int)s_use_stop_read, st, flag, b[0], b[1], b[2], b[3], b[4], b[5], b[6]);
}

/**
 * 主动折叠探测：改 PSCTRL 后若 DATA1_PS 跟着变，说明 0x11 映到了 0x01。
 * 仅看“数值碰巧等于配置”会在上电未转换时误判。
 */
static bool stk_poke_fold(void)
{
    uint8_t old_ps = 0;
    uint8_t d1_before = 0;
    uint8_t d1_poke = 0;
    uint8_t d1_restore = 0;
    const uint8_t poke = 0x35; /* IT/GAIN 合法且不同于默认 0x31 */

    (void)stk_read_u8(STK_REG_PSCTRL, &old_ps);
    (void)stk_read_u8(STK_REG_DATA1_PS, &d1_before);
    (void)stk_write(STK_REG_PSCTRL, poke);
    vTaskDelay(pdMS_TO_TICKS(5));
    (void)stk_read_u8(STK_REG_DATA1_PS, &d1_poke);
    (void)stk_write(STK_REG_PSCTRL, old_ps ? old_ps : STK_PSCTRL_VAL);
    vTaskDelay(pdMS_TO_TICKS(5));
    (void)stk_read_u8(STK_REG_DATA1_PS, &d1_restore);

    const bool folded = (d1_poke == poke) && (d1_before == old_ps || d1_before == d1_poke);
    ESP_LOGI(TAG, "fold-poke PSCTRL %02X→%02X DATA1_PS %02X→%02X→%02X → %s", old_ps, poke,
             d1_before, d1_poke, d1_restore, folded ? "FOLDED" : "OK(data!=cfg)");
    return folded;
}

static bool stk_seq_no_autoinc(void)
{
    uint8_t reg = STK_REG_FLAG;
    uint8_t win[5] = {0};
    if (i2c_master_transmit_receive(s_dev, &reg, 1, win, sizeof(win), 120) != ESP_OK) {
        return true;
    }
    bool all_ff = true;
    for (int i = 1; i < (int)sizeof(win); i++) {
        if (win[i] != 0xFF) {
            all_ff = false;
            break;
        }
    }
    uint8_t st = 0;
    (void)stk_read_u8(STK_REG_STATE, &st);
    if (win[0] == st && all_ff) {
        ESP_LOGI(TAG, "seq-read no auto-inc (use byte reads) %02X FF..", win[0]);
        return true;
    }
    return false;
}

/** 等 ALSDR/PSDR，最长 wait_ms；转换中勿把 FLAG==STATE 当失败 */
static bool stk_wait_data_ready(uint32_t wait_ms, uint8_t *flag_out)
{
    const TickType_t t0 = xTaskGetTickCount();
    uint8_t flag = 0;
    while ((xTaskGetTickCount() - t0) < pdMS_TO_TICKS(wait_ms)) {
        if (stk_read_u8(STK_REG_FLAG, &flag) == ESP_OK) {
            if ((flag & (STK_FLG_ALSDR | STK_FLG_PSDR)) != 0) {
                if (flag_out) {
                    *flag_out = flag;
                }
                return true;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (flag_out) {
        *flag_out = flag;
    }
    return false;
}

/** 样本是否像“配置镜像”而非 ADC */
static bool stk_sample_looks_mirrored(uint16_t ps, uint16_t als, uint8_t psctrl, uint8_t alsctrl,
                                     uint8_t led, uint8_t inten)
{
    const uint16_t ps_m = ((uint16_t)psctrl << 8) | alsctrl;
    const uint16_t als_m = ((uint16_t)led << 8) | inten;
    return (ps == ps_m) && (als == als_m);
}

bool stk3311_map_folded(void)
{
    return s_fold;
}

#define STK_STATE_PS_ONLY 0x01 /* EN_PS，无 WAIT：持续 PS 刷新，LED 按 DT 点亮 */
#define STK_PSCTRL_LONG   0x3F /* GAIN x64 + 最长 IT，拉长单次 LED 导通 */
#define STK_LED_ON_MS     700
#define STK_LED_OFF_MS    350

/**
 * 灭灯只拉 STATE=STANDBY，禁止写 LEDCTRL=0x00。
 * 部分克隆片写 DT=0 后 LDR 驱动起不来，后续再写 0xFF 也不闪。
 */
static void stk_ir_led_off(void)
{
    (void)stk_write(STK_REG_STATE, STK_STATE_STANDBY);
}

static esp_err_t stk_ir_led_on_checked(uint8_t *state_rb, uint8_t *led_rb, uint8_t *ps_rb)
{
    /* 先配 LED/PS，再开 STATE；LEDCTRL 保持 0xFF，勿清零 */
    esp_err_t e1 = stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
    esp_err_t e2 = stk_write(STK_REG_PSCTRL, STK_PSCTRL_LONG);
    esp_err_t e3 = stk_write(STK_REG_WAIT, 0x00);
    esp_err_t e4 = stk_write(STK_REG_STATE, STK_STATE_PS_ONLY);
    uint8_t st = 0;
    uint8_t led = 0;
    uint8_t ps = 0;
    (void)stk_read_u8(STK_REG_STATE, &st);
    (void)stk_read_u8(STK_REG_LEDCTRL, &led);
    (void)stk_read_u8(STK_REG_PSCTRL, &ps);
    if (state_rb) {
        *state_rb = st;
    }
    if (led_rb) {
        *led_rb = led;
    }
    if (ps_rb) {
        *ps_rb = ps;
    }
    if (e1 != ESP_OK || e2 != ESP_OK || e3 != ESP_OK || e4 != ESP_OK) {
        return ESP_FAIL;
    }
    /* 期望 STATE 含 EN_PS、LED DT 非 0 */
    if ((st & 0x01) == 0 || (led & 0x3F) == 0) {
        return ESP_ERR_INVALID_RESPONSE;
    }
    return ESP_OK;
}

esp_err_t stk3311_ir_blink(int pulses)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (pulses < 1) {
        pulses = 1;
    }
    if (pulses > 12) {
        pulses = 12;
    }
    ESP_LOGI(TAG, "IR blink %dx (%dms on / %dms off) — 看开孔/摄像头", pulses, STK_LED_ON_MS,
             STK_LED_OFF_MS);
    for (int i = 0; i < pulses; i++) {
        uint8_t st = 0;
        uint8_t led = 0;
        uint8_t ps = 0;
        esp_err_t er = stk_ir_led_on_checked(&st, &led, &ps);
        ESP_LOGI(TAG, "IR on#%d wr=%s STATE=%02X LED=%02X PS=%02X", i + 1, esp_err_to_name(er), st,
                 led, ps);
        vTaskDelay(pdMS_TO_TICKS(STK_LED_ON_MS));
        stk_ir_led_off();
        vTaskDelay(pdMS_TO_TICKS(STK_LED_OFF_MS));
    }
    stk_ir_led_off();
    (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
    return ESP_OK;
}

esp_err_t stk3311_ir_flash_visible(uint32_t duration_ms)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (duration_ms < (STK_LED_ON_MS + STK_LED_OFF_MS)) {
        duration_ms = STK_LED_ON_MS + STK_LED_OFF_MS;
    }
    if (duration_ms > 15000) {
        duration_ms = 15000;
    }
    const int period = STK_LED_ON_MS + STK_LED_OFF_MS;
    const int cycles = (int)((duration_ms + period - 1) / period);
    ESP_LOGI(TAG, "IR visible flash %lums (~%d x %dms) — 禁写 LEDCTRL=0；用摄像头看开孔",
             (unsigned long)duration_ms, cycles, period);

    int ok_n = 0;
    for (int i = 0; i < cycles; i++) {
        uint8_t st = 0;
        uint8_t led = 0;
        uint8_t ps = 0;
        esp_err_t er = stk_ir_led_on_checked(&st, &led, &ps);
        if (er == ESP_OK) {
            ok_n++;
        }
        ESP_LOGI(TAG, "IR pulse %d/%d wr=%s STATE=%02X LED=%02X PSCTRL=%02X", i + 1, cycles,
                 esp_err_to_name(er), st, led, ps);
        vTaskDelay(pdMS_TO_TICKS(STK_LED_ON_MS));
        stk_ir_led_off();
        uint8_t st_off = 0xFF;
        (void)stk_read_u8(STK_REG_STATE, &st_off);
        ESP_LOGI(TAG, "IR off  STATE=%02X (expect 00)", st_off);
        vTaskDelay(pdMS_TO_TICKS(STK_LED_OFF_MS));
    }
    stk_ir_led_off();
    (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
    (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);
    ESP_LOGI(TAG, "IR flash done ok_pulses=%d/%d (reg OK≠optical; 无红光则查 LEDA/LDR 供电)", ok_n,
             cycles);
    /* 打光后再猎一次：捕捉仅在 IR 下变化的窗 */
    s_hunted = false;
    (void)stk3311_hunt_live_regs();
    return (ok_n > 0) ? ESP_OK : ESP_FAIL;
}

esp_err_t stk3311_proximity_arm(bool enable)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    if (enable) {
        (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
        (void)stk_write(STK_REG_PSCTRL, 0x3F);
        (void)stk_write(STK_REG_ALSCTRL, s_alsctrl_use);
        (void)stk_write(STK_REG_WAIT, 0x08);
        (void)stk_write(STK_REG_INT, 0x01);
        (void)stk_write(STK_REG_STATE, STK_STATE_PS_WAIT);
        ESP_LOGI(TAG, "proximity ARM led=FF psctrl=3F state=05 fold=%d adc=%d", (int)s_fold,
                 (int)s_adc_ok);
    } else {
        (void)stk_write(STK_REG_STATE, STK_STATE_STANDBY);
        (void)stk_write(STK_REG_PSCTRL, STK_PSCTRL_VAL);
        (void)stk_write(STK_REG_WAIT, 0x00);
        (void)stk_write(STK_REG_INT, 0x00);
        (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
        (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);
        ESP_LOGI(TAG, "proximity DISARM → ALS+PS+WAIT");
    }
    return ESP_OK;
}

void stk3311_deinit(void)
{
    if (s_dev != NULL) {
        (void)i2c_master_bus_rm_device(s_dev);
        s_dev = NULL;
    }
    s_pid = 0;
    s_adc_ok = false;
    s_led_ok = false;
    s_fold = false;
    s_seq_no_autoinc = false;
    s_use_stop_read = false;
    s_alsctrl_use = STK_ALSCTRL_VAL;
    s_reg_ps = STK_REG_DATA1_PS;
    s_reg_als = STK_REG_DATA1_ALS;
    s_reg_ir = STK_REG_DATA1_IR;
    s_live_map = false;
    s_hunted = false;
}

static void stk_snap_regs(uint8_t *buf, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        buf[i] = 0xEE;
        (void)stk_read_u8((uint8_t)i, &buf[i]);
    }
}

/** 地址低 4bit 折叠：0x1X/0x2X/0x3X 与 0x0X 同值 */
static bool stk_addr_fold_4bit(const uint8_t *m, size_t n)
{
    int bad = 0;
    int checks = 0;
    for (size_t i = 0; i < 0x10 && (i + 0x10) < n; i++) {
        checks++;
        if (m[i] != m[i + 0x10] || (i + 0x20 < n && m[i] != m[i + 0x20])) {
            bad++;
        }
    }
    /* 大半镜像一致 → 4bit 地址解码 */
    return checks > 0 && bad <= 2;
}

/** 该字节是否只是低区控制寄存器的镜像 */
static bool stk_is_ctrl_alias(uint8_t addr, uint8_t val, const uint8_t *map)
{
    const uint8_t lo = (uint8_t)(addr & 0x0F);
    return map[lo] == val;
}

/**
 * 猎真数窗：
 * 1) 固定配置下连拍 — ADC 会抖，纯镜像不会
 * 2) 改 STATE/PSCTRL 的 Δ 若等于 ctrl 镜像则丢弃（上次误把 0x10/0x20 当 ADC）
 */
esp_err_t stk3311_hunt_live_regs(void)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    enum { N = 0x40 };
    uint8_t a[N];
    uint8_t b[N];
    uint8_t lit[N];

    s_hunted = true;
    s_live_map = false;
    s_reg_ps = STK_REG_DATA1_PS;
    s_reg_als = STK_REG_DATA1_ALS;
    s_reg_ir = STK_REG_DATA1_IR;

    /* —— 固定配置双采样（不改任何 CTRL）—— */
    (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
    (void)stk_write(STK_REG_PSCTRL, STK_PSCTRL_LONG);
    (void)stk_write(STK_REG_ALSCTRL, s_alsctrl_use);
    (void)stk_write(STK_REG_WAIT, 0x00);
    (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);
    vTaskDelay(pdMS_TO_TICKS(120));
    stk_snap_regs(a, N);
    vTaskDelay(pdMS_TO_TICKS(120));
    stk_snap_regs(b, N);

    const bool fold4 = stk_addr_fold_4bit(a, N);
    if (fold4) {
        ESP_LOGW(TAG, "hunt: 4-bit addr fold (0x1X/2X/3X==0x0X) — no independent ADC map");
        s_fold = true;
        s_adc_ok = false;
    }

    int spontaneous = 0;
    ESP_LOGI(TAG, "hunt: fixed-cfg sample A→B (true ADC should jitter)");
    for (int i = 0; i < N; i++) {
        if (a[i] == b[i]) {
            continue;
        }
        if (stk_is_ctrl_alias((uint8_t)i, a[i], a) && stk_is_ctrl_alias((uint8_t)i, b[i], b)) {
            continue; /* 控制镜像上的抖动忽略 */
        }
        /* 跳过 STATE/FLAG 类低地址自身 */
        if ((i & 0x0F) <= 0x05) {
            continue;
        }
        spontaneous++;
        ESP_LOGI(TAG, "  liveΔ[%02X] %02X → %02X (not ctrl-alias)", i, a[i], b[i]);
    }

    /* —— 再做 dark/IR，但只统计「非 ctrl 镜像」的变化 —— */
    (void)stk_write(STK_REG_STATE, 0x02);
    (void)stk_write(STK_REG_PSCTRL, STK_PSCTRL_VAL);
    vTaskDelay(pdMS_TO_TICKS(100));
    stk_snap_regs(a, N);
    (void)stk_write(STK_REG_PSCTRL, STK_PSCTRL_LONG);
    (void)stk_write(STK_REG_STATE, STK_STATE_PS_ONLY);
    vTaskDelay(pdMS_TO_TICKS(200));
    stk_snap_regs(lit, N);

    int real_delta = 0;
    uint8_t best = 0;
    int best_score = -1;
    ESP_LOGI(TAG, "hunt: ALS→PS diff (reject ctrl aliases)");
    for (int i = 0; i < N; i++) {
        if (a[i] == lit[i]) {
            continue;
        }
        const bool alias = stk_is_ctrl_alias((uint8_t)i, lit[i], lit) &&
                           stk_is_ctrl_alias((uint8_t)i, a[i], a);
        ESP_LOGI(TAG, "  Δ[%02X] %02X → %02X%s", i, a[i], lit[i], alias ? " [CTRL-ALIAS]" : "");
        if (alias || (i & 0x0F) <= 0x05) {
            continue;
        }
        real_delta++;
        if (i < N - 1 && a[i + 1] != lit[i + 1] &&
            !stk_is_ctrl_alias((uint8_t)(i + 1), lit[i + 1], lit)) {
            const int score = abs((int)lit[i] - (int)a[i]) + abs((int)lit[i + 1] - (int)a[i + 1]);
            if (score > best_score) {
                best_score = score;
                best = (uint8_t)i;
            }
        }
    }

    (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);

    if (spontaneous > 0 && best_score > 0) {
        s_reg_ps = best;
        s_reg_als = best;
        s_live_map = true;
        s_adc_ok = true;
        s_fold = false;
        ESP_LOGI(TAG, "hunt: REAL window @0x%02X score=%d spont=%d", best, best_score, spontaneous);
        return ESP_OK;
    }

    if (real_delta == 0 && spontaneous == 0) {
        ESP_LOGW(TAG,
                 "hunt: no real ADC — all Δ are STATE/PSCTRL mirrors (e.g. 1855=0x073F). "
                 "lux/PS on UI were FAKE");
    } else {
        ESP_LOGW(TAG, "hunt: spont=%d realΔ=%d — insufficient for live map", spontaneous, real_delta);
    }
    s_live_map = false;
    s_adc_ok = false;
    s_fold = true;
    s_reg_ps = STK_REG_DATA1_PS;
    s_reg_als = STK_REG_DATA1_ALS;
    return ESP_ERR_NOT_FOUND;
}

/** 读数是否等于「当前 STATE|PSCTRL」或「LED|INT」拼出来的假 16bit */
static bool stk_u16_is_ctrl_pack(uint16_t v, uint8_t hi_reg_val, uint8_t lo_reg_val)
{
    return v == (uint16_t)(((uint16_t)hi_reg_val << 8) | lo_reg_val);
}

bool stk3311_has_adc(void)
{
    return s_adc_ok;
}

bool stk3311_led_ok(void)
{
    return s_led_ok;
}

uint8_t stk3311_pdtid(void)
{
    return s_pid;
}

static esp_err_t stk_apply_config(void)
{
    (void)stk_write(STK_REG_STATE, STK_STATE_STANDBY);
    vTaskDelay(pdMS_TO_TICKS(5));
    (void)stk_write(STK_REG_PSCTRL, STK_PSCTRL_VAL);
    (void)stk_write(STK_REG_ALSCTRL, STK_ALSCTRL_VAL);
    (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
    (void)stk_write(STK_REG_INT, 0x00);
    (void)stk_write(STK_REG_WAIT, 0x07); /* 给 PS/ALS 一点 WAIT，手册常用 */
    /* 阈值拉满：避免未配 INT 时误触发，不影响 DATA */
    (void)stk_write(STK_REG_THDH1_PS, 0xFF);
    (void)stk_write(STK_REG_THDH2_PS, 0xFF);
    (void)stk_write(STK_REG_THDL1_PS, 0x00);
    (void)stk_write(STK_REG_THDL2_PS, 0x00);
    (void)stk_write(STK_REG_THDH1_ALS, 0xFF);
    (void)stk_write(STK_REG_THDH2_ALS, 0xFF);
    (void)stk_write(STK_REG_THDL1_ALS, 0x00);
    (void)stk_write(STK_REG_THDL2_ALS, 0x00);
    return ESP_OK;
}

static bool stk_try_read_path(bool use_stop, bool do_soft_reset)
{
    s_use_stop_read = use_stop;
    s_fold = false;
    s_adc_ok = false;

    if (do_soft_reset) {
        (void)stk_write(STK_REG_SOFT_RST, 0x00);
        vTaskDelay(pdMS_TO_TICKS(20));
    }

    if (stk_write(STK_REG_STATE, STK_STATE_STANDBY) != ESP_OK) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(5));

    /* 先读 PDTID（复位后需已退出 soft-reset） */
    (void)stk_read_u8(STK_REG_PDTID, &s_pid);

    if (stk_write(STK_REG_STATE, STK_STATE_ALS_PS) != ESP_OK) {
        return false;
    }
    vTaskDelay(pdMS_TO_TICKS(10));
    uint8_t st = 0;
    if (stk_read_u8(STK_REG_STATE, &st) != ESP_OK || (st & 0x03) != 0x03) {
        ESP_LOGW(TAG, "STATE not STK-like rd=0x%02X (stop=%d rst=%d)", st, (int)use_stop,
                 (int)do_soft_reset);
        return false;
    }

    stk_apply_config();

    uint8_t rb_led = 0;
    uint8_t rb_als = 0;
    uint8_t rb_ps = 0;
    uint8_t rb_int = 0;
    (void)stk_read_u8(STK_REG_LEDCTRL, &rb_led);
    (void)stk_read_u8(STK_REG_ALSCTRL, &rb_als);
    (void)stk_read_u8(STK_REG_PSCTRL, &rb_ps);
    (void)stk_read_u8(STK_REG_INT, &rb_int);
    s_led_ok = (rb_led & 0x3F) != 0;
    s_alsctrl_use = (rb_als == STK_ALSCTRL_VAL) ? STK_ALSCTRL_VAL : rb_als;
    if (rb_als != STK_ALSCTRL_VAL) {
        ESP_LOGW(TAG, "ALSCTRL wr=0x%02X rd=0x%02X → use rd", STK_ALSCTRL_VAL, rb_als);
    }
    ESP_LOGI(TAG, "path stop=%d rst=%d PDTID=0x%02X PS=%02X ALS=%02X LED=%02X INT=%02X %s",
             (int)use_stop, (int)do_soft_reset, s_pid, rb_ps, rb_als, rb_led, rb_int,
             s_led_ok ? "LED_CFG_OK" : "LED_DT0");

    /* 使能 ALS+PS+WAIT，等足够长的积分 */
    (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);
    uint8_t flag = 0;
    const bool ready = stk_wait_data_ready(500, &flag);
    stk_dump_data_window(ready ? "after-DR" : "after-timeout");

    s_seq_no_autoinc = stk_seq_no_autoinc();
    s_fold = stk_poke_fold();

    uint16_t ps = 0;
    uint16_t als = 0;
    uint16_t ir = 0;
    (void)stk_read_u16_be(STK_REG_DATA1_PS, &ps);
    (void)stk_read_u16_be(STK_REG_DATA1_ALS, &als);
    (void)stk_read_u16_be(STK_REG_DATA1_IR, &ir);

    const bool mirrored = stk_sample_looks_mirrored(ps, als, rb_ps, rb_als, rb_led, rb_int);
    const bool flag_dr = (flag & (STK_FLG_ALSDR | STK_FLG_PSDR)) != 0;
    /* 真数条件：主动 poke 未折叠；样本不是配置镜像；有 DR 或数值非镜像且非全 FF */
    s_adc_ok = !s_fold && !mirrored && als != 0xFFFF && ps != 0xFFFF &&
               (flag_dr || (ps != 0 || als != 0));

    /* 若 poke 显示折叠但 FLAG 已有 DR 且数据不像镜像，以数据为准（误判保护） */
    if (s_fold && flag_dr && !mirrored && als != 0xFFFF) {
        ESP_LOGW(TAG, "poke fold but sample OK — trust ADC");
        s_fold = false;
        s_adc_ok = true;
    }

    ESP_LOGI(TAG,
             "verdict led=%d adc=%d fold=%d no_autoinc=%d FLAG=0x%02X als=%u ps=%u ir=%u ready=%d",
             (int)s_led_ok, (int)s_adc_ok, (int)s_fold, (int)s_seq_no_autoinc, flag, (unsigned)als,
             (unsigned)ps, (unsigned)ir, (int)ready);

    (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);
    return s_adc_ok || s_led_ok; /* LED 通也算绑定成功，便于闪灯自检 */
}

esp_err_t stk3311_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit)
{
    ESP_RETURN_ON_FALSE(bus != NULL, ESP_ERR_INVALID_STATE, TAG, "I2C bus NULL");
    stk3311_deinit();

    if (i2c_master_probe(bus, addr_7bit, 80) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }

    i2c_device_config_t cfg = {
        .dev_addr_length = I2C_ADDR_BIT_LEN_7,
        .device_address = addr_7bit,
        .scl_speed_hz = 100000,
    };
    ESP_RETURN_ON_ERROR(i2c_master_bus_add_device(bus, &cfg, &s_dev), TAG, "add");
    vTaskDelay(pdMS_TO_TICKS(3));

    /*
     * 路径：先无 soft-reset + RS；若仅 LED 通且未折叠再试 STOP / soft-reset。
     * fold-poke 一旦 FOLDED（DATA1_PS 跟着 PSCTRL 变）= 硅片地址映射折叠，
     * 再换时序也无法读出 ADC，直接停止重试。
     */
    static const struct {
        bool stop;
        bool rst;
    } paths[] = {
        {false, false},
        {true, false},
        {false, true},
        {true, true},
    };

    bool bound = false;
    for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); i++) {
        ESP_LOGI(TAG, "try path#%u stop=%d soft_rst=%d @0x%02X", (unsigned)i, (int)paths[i].stop,
                 (int)paths[i].rst, addr_7bit);
        if (!stk_try_read_path(paths[i].stop, paths[i].rst)) {
            continue;
        }
        bound = true;
        if (s_adc_ok) {
            break;
        }
        if (s_fold) {
            ESP_LOGW(TAG, "std map fold @0x%02X — will hunt live regs (no data suppress)", addr_7bit);
            break;
        }
    }

    if (!bound) {
        stk3311_deinit();
        return ESP_ERR_NOT_FOUND;
    }

    (void)stk3311_hunt_live_regs();
    /* fold 片少刷 FAKE；正品片保留多次 raw */
    s_log_left = s_adc_ok ? 12 : 2;
    ESP_LOGI(TAG, "bound @0x%02X PDTID=0x%02X adc=%d fold=%d live=%d stop=%d ps@%02X als@%02X",
             addr_7bit, s_pid, (int)s_adc_ok, (int)s_fold, (int)s_live_map, (int)s_use_stop_read,
             s_reg_ps, s_reg_als);
    if (!s_adc_ok) {
        ESP_LOGW(TAG,
                 "==== ALS HW ticket (转发硬件) ====\n"
                 "  I2C 7bit=0x%02X ACK  LEDCTRL=OK  PDTID=0x%02X(正品STK应为0x12/15/1E)\n"
                 "  故障: 地址线仅解码低4bit → 0x1X/2X/3X 镜像 0x0X；DATA1_PS(0x11)≡PSCTRL(0x01)\n"
                 "  后果: 无独立 ALS/PS ADC 窗；读数=STATE|CFG 拼接假数；INT 不翻转\n"
                 "  软件已穷尽: RS/STOP、soft-rst、固定配置抖窗、IR 差分猎窗 — 均无真数\n"
                 "  请查: ①模组丝印/BOM是否正品STK3311 ②FPC SDA/SCL/INT/VDD/LEDA/LDR/GND\n"
                 "        ③换已知良品模组复测；④逻辑分析仪确认写0x11读回≠0x01\n"
                 "==== end ticket ====",
                 addr_7bit, s_pid);
    }
    return ESP_OK;
}

esp_err_t stk3311_read(float *lux, uint16_t *als_out, uint16_t *ir_out, uint16_t *ps_out)
{
    ESP_RETURN_ON_FALSE(s_dev != NULL, ESP_ERR_INVALID_STATE, TAG, "not init");
    ESP_RETURN_ON_FALSE(lux != NULL, ESP_ERR_INVALID_ARG, TAG, "null");

    if (!s_hunted) {
        (void)stk3311_hunt_live_regs();
    }

    (void)stk_write(STK_REG_ALSCTRL, s_alsctrl_use);
    (void)stk_write(STK_REG_LEDCTRL, STK_LED_VAL);
    (void)stk_write(STK_REG_STATE, STK_STATE_ALS_PS_WAIT);

    uint8_t flag = 0;
    uint8_t st = 0;
    /* 折叠片无 DR 位，短读即可，避免 UI 卡 200ms */
    if (s_fold || !s_adc_ok) {
        vTaskDelay(pdMS_TO_TICKS(5));
        (void)stk_read_u8(STK_REG_FLAG, &flag);
    } else {
        (void)stk_wait_data_ready(200, &flag);
    }
    (void)stk_read_u8(STK_REG_STATE, &st);

    uint8_t rb_ps = 0;
    uint8_t rb_als = 0;
    uint8_t rb_led = 0;
    uint8_t rb_int = 0;
    (void)stk_read_u8(STK_REG_PSCTRL, &rb_ps);
    (void)stk_read_u8(STK_REG_ALSCTRL, &rb_als);
    (void)stk_read_u8(STK_REG_LEDCTRL, &rb_led);
    (void)stk_read_u8(STK_REG_INT, &rb_int);

    uint16_t ps = 0;
    uint16_t als = 0;
    uint16_t ir = 0;
    (void)stk_read_u16_be(s_reg_ps, &ps);
    (void)stk_read_u16_be(s_reg_als, &als);
    (void)stk_read_u16_be(s_reg_ir, &ir);

    const bool pack_st_ps = stk_u16_is_ctrl_pack(ps, st, rb_ps) || stk_u16_is_ctrl_pack(ps, flag, rb_ps);
    const bool pack_led_int = stk_u16_is_ctrl_pack(als, rb_led, rb_int);
    const bool pack_st_ps_als =
        stk_u16_is_ctrl_pack(als, st, rb_ps) || stk_u16_is_ctrl_pack(als, flag, rb_ps);
    const bool mirrored = stk_sample_looks_mirrored(ps, als, rb_ps, rb_als, rb_led, rb_int);
    const bool fake = !s_live_map && (mirrored || pack_st_ps || pack_st_ps_als || pack_led_int ||
                                      (ps == als && pack_st_ps));

    /* 假数仍原样打出便于对照，但 lux 置 0、adc_ok=0，避免 UI 当成真光照 */
    s_adc_ok = s_live_map && !fake;
    if (fake) {
        s_fold = true;
        if (als_out) {
            *als_out = als; /* 保留 raw 便于 log；上层用 adc_ok 区分 */
        }
        if (ir_out) {
            *ir_out = ir;
        }
        if (ps_out) {
            *ps_out = ps;
        }
        *lux = 0.0f;
        if (s_log_left > 0) {
            s_log_left--;
            ESP_LOGW(TAG,
                     "FAKE data (ctrl pack) als=%u ps=%u == STATE|PS %02X%02X — not ADC (was lux≈%.1f)",
                     (unsigned)als, (unsigned)ps, st, rb_ps, (double)((float)als * STK_LUX_PER_LSB));
        }
        return ESP_OK;
    }

    if (als_out) {
        *als_out = als;
    }
    if (ir_out) {
        *ir_out = ir;
    }
    if (ps_out) {
        *ps_out = ps;
    }
    *lux = (float)als * STK_LUX_PER_LSB;

    if (s_log_left > 0) {
        s_log_left--;
        ESP_LOGI(TAG,
                 "raw FLAG=%02X als=%u@%02X ps=%u@%02X ir=%u@%02X lux=%.1f fold=%d live=%d", flag,
                 (unsigned)als, s_reg_als, (unsigned)ps, s_reg_ps, (unsigned)ir, s_reg_ir, *lux,
                 (int)s_fold, (int)s_live_map);
    }
    return ESP_OK;
}
