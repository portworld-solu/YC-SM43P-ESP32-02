#include "board_ethernet_ch390.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "sdkconfig.h"

#if defined(CONFIG_BOARD_ETH_CH390_ENABLE) && CONFIG_BOARD_ETH_CH390_ENABLE

#include "esp_eth.h"
#include "esp_eth_driver.h"
#include "esp_eth_mac_ch390.h"
#include "esp_eth_netif_glue.h"
#include "esp_eth_phy_ch390.h"
#include "esp_event.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_system.h"
#include "esp_heap_caps.h"

#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_rom_sys.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "withthewind_board_lvgl_init.h"
#include "board_io_expander.h"
#include "ui_runtime.h"
#include "wifi_bemfa_client.h"
#include "wifi_ha_mqtt_client.h"
#include "app_features.h"

static const char *TAG = "board_eth";

static esp_eth_handle_t s_eth_hdl = NULL;
static esp_netif_t *s_eth_netif = NULL;
static esp_eth_netif_glue_handle_t s_eth_glue = NULL;
static esp_event_handler_instance_t s_eth_ip_inst = NULL;
static esp_event_handler_instance_t s_eth_event_inst = NULL;
static volatile bool s_eth_traffic_paused = false;
static bool s_eth_started = false;
static bool s_eth_link_up = false;
static bool s_eth_log_muted = false;
static TickType_t s_spi_skip_log_tick = 0;
static uint32_t s_spi_xfer_err_count = 0;
/** esp_eth_start/stop 内 ioctl 仍需 SPI，须绕过 pause/低堆门禁。 */
static bool s_spi_mgmt_allow = false;
/** 位带亦读不到 VID → 硬件无响应，禁止反复 install 刷屏。 */
static bool s_eth_hw_dead = false;
/** 位带探测发现需对调 MISO/MOSI（原理图与默认 sdkconfig 不符）。 */
static bool s_eth_swap_miso_mosi = false;
/** 位带探测发现 CS 需高有效（极少见；诊断用）。 */
static bool s_eth_cs_active_high = false;

#define BOARD_ETH_CS_SETUP_US  50
#define BOARD_ETH_CS_HOLD_US   10

static bool board_ch390_vid_ok(uint8_t vidl, uint8_t vidh)
{
    return vidh == 0x1C && vidl == 0x00;
}

/** GPIO CS 位带读寄存器（新板 CS=MCU GPIO）。 */
static esp_err_t board_ch390_gpio_cs_bitbang_read(int cs, int miso, int mosi, int sclk, uint8_t reg,
                                                  uint8_t *out)
{
    if (out == NULL || cs < 0) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t opcode = (uint8_t)(reg & 0x7Fu);
    uint8_t data = 0;

    gpio_set_level((gpio_num_t)cs, 0);
    esp_rom_delay_us(BOARD_ETH_CS_SETUP_US);
    for (int phase = 0; phase < 2; phase++) {
        const uint8_t txb = (phase == 0) ? opcode : 0x00;
        uint8_t rxb = 0;
        for (int bit = 7; bit >= 0; bit--) {
            gpio_set_level((gpio_num_t)mosi, (txb >> bit) & 1);
            esp_rom_delay_us(1);
            gpio_set_level((gpio_num_t)sclk, 1);
            esp_rom_delay_us(1);
            rxb = (uint8_t)((rxb << 1) | (gpio_get_level((gpio_num_t)miso) & 1));
            gpio_set_level((gpio_num_t)sclk, 0);
            esp_rom_delay_us(1);
        }
        if (phase == 1) {
            data = rxb;
        }
    }
    esp_rom_delay_us(BOARD_ETH_CS_HOLD_US);
    gpio_set_level((gpio_num_t)cs, 1);
    *out = data;
    return ESP_OK;
}

/**
 * 新板探测：CS=GPIO，可选读扩展器 INT/RST。
 * @return true 若 VID=1C00
 */
static bool board_ch390_probe_vid_gpio_cs(int cs, int miso, int mosi, int sclk)
{
    gpio_config_t out_cfg = {
        .pin_bit_mask = (1ULL << (unsigned)cs) | (1ULL << (unsigned)mosi) | (1ULL << (unsigned)sclk),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config_t in_cfg = {
        .pin_bit_mask = (1ULL << (unsigned)miso),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&out_cfg) != ESP_OK || gpio_config(&in_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "CH390 GPIO-CS probe: gpio_config failed");
        return false;
    }
    gpio_set_level((gpio_num_t)cs, 1);
    gpio_set_level((gpio_num_t)mosi, 0);
    gpio_set_level((gpio_num_t)sclk, 0);

#if CONFIG_BOARD_ETH_CH390_RST_VIA_IO_EXPANDER
    (void)board_io_expander_ch390_reset_pulse();
#else
    vTaskDelay(pdMS_TO_TICKS(50));
#endif

#if defined(CONFIG_BOARD_ETH_CH390_INT_VIA_IO_EXPANDER) && CONFIG_BOARD_ETH_CH390_INT_VIA_IO_EXPANDER
    {
        int int_lvl = -1;
        if (board_io_expander_ch390_int_get(&int_lvl) == ESP_OK) {
            ESP_LOGI(TAG, "CH390 expander INT(P0.5)=%d (input)", int_lvl);
        }
    }
#endif

    uint8_t vidl = 0xFF, vidh = 0xFF;
    (void)board_ch390_gpio_cs_bitbang_read(cs, miso, mosi, sclk, 0x28, &vidl);
    (void)board_ch390_gpio_cs_bitbang_read(cs, miso, mosi, sclk, 0x29, &vidh);
    const bool ok = board_ch390_vid_ok(vidl, vidh);
    ESP_LOGI(TAG, "CH390 GPIO-CS bitbang VID=%02X%02X %s CS=%d MISO=%d MOSI=%d SCLK=%d",
             vidh, vidl, ok ? "OK" : "FAIL", cs, miso, mosi, sclk);

    /* CS 保持 GPIO 输出空闲高，供后续软件片选；仅交还数据脚给 SPI 外设。
     * 勿用硬件 CS：与 RGB DATA0 同脚时 HW CS 会读到垃圾（曾见 VID=F8F8）。 */
    gpio_set_level((gpio_num_t)cs, 1);
    gpio_reset_pin((gpio_num_t)miso);
    gpio_reset_pin((gpio_num_t)mosi);
    gpio_reset_pin((gpio_num_t)sclk);
    return ok;
}

static void board_eth_stop_driver(void);
static esp_err_t board_eth_start_driver(void);
static void board_eth_soft_pause(const char *why);

/** WiFi/BLE 运行时 SPI 门禁（驱动已安装后的 xfer）。 */
#define BOARD_ETH_SPI_RUNTIME_MIN_FREE  2048u
/** esp_eth_start 门禁：CH390 SPI 需 DMA 能力内部 RAM。 */
#define BOARD_ETH_START_MIN_DMA_FREE    1536u
#define BOARD_ETH_START_MIN_DMA_LARGEST 1280u
/** CH390 init：RX task 栈(字) + RX buf + 驱动结构。 */
#define BOARD_ETH_INIT_MIN_INT_HEAP   6144u
#define BOARD_ETH_INIT_MIN_LARGEST    4096u
/** 2048 ≥ ETH_MAX_PACKET_SIZE(1522)；SPI_DMA 启用时 bus max_transfer_sz。 */
#define BOARD_ETH_SPI_MAX_XFER          2048u
/** 2048 字导致 ch390_tsk stack overflow，勿再降低。 */
#define BOARD_ETH_RX_TASK_STACK       3072

static void board_eth_log_heap(const char *where)
{
    ESP_LOGW(TAG, "%s: dma free=%lu largest=%lu int=%lu",
             where,
             (unsigned long)heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL),
             (unsigned long)heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL),
             (unsigned long)esp_get_free_internal_heap_size());
}

static bool board_eth_heap_ok_for_start(void)
{
    const size_t free_bytes = heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    return free_bytes >= BOARD_ETH_START_MIN_DMA_FREE && largest >= BOARD_ETH_START_MIN_DMA_LARGEST;
}

static bool board_eth_heap_ok_for_spi_xfer(void)
{
    const size_t free_bytes = heap_caps_get_free_size(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    return free_bytes >= BOARD_ETH_SPI_RUNTIME_MIN_FREE && largest >= 1024u;
}

#if defined(CONFIG_BOARD_ETH_CH390_SPI_HOST_SPI3) && CONFIG_BOARD_ETH_CH390_SPI_HOST_SPI3
#define BOARD_ETH_SPI_HOST SPI3_HOST
#else
#define BOARD_ETH_SPI_HOST SPI2_HOST
#endif

/* 软件 CS（扩展器或 MCU GPIO）+ opcode 数据相位：与位带探测一致，避免 HW CS 争用。 */
#define BOARD_ETH_USE_SOFT_SPI 1

#if BOARD_ETH_USE_SOFT_SPI

typedef struct {
    spi_device_handle_t hdl;
    SemaphoreHandle_t lock;
    uint8_t *tx;
    uint8_t *rx;
    int cs_gpio; /* >=0: MCU GPIO CS；<0: 扩展器 CS（旧板） */
} board_ch390_spi_ctx_t;

static int s_soft_cs_gpio = -1;

static esp_err_t board_ch390_soft_cs_set(int cs_gpio, bool selected)
{
#if CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    if (cs_gpio < 0) {
        return board_io_expander_ch390_cs_set(selected);
    }
#else
    (void)0;
#endif
    if (cs_gpio < 0) {
        return ESP_ERR_INVALID_STATE;
    }
    /* selected：CS 低有效（可被 s_eth_cs_active_high 反相） */
    const int level = s_eth_cs_active_high ? (selected ? 1 : 0) : (selected ? 0 : 1);
    gpio_set_level((gpio_num_t)cs_gpio, level);
    return ESP_OK;
}

#if CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
/** cs_active_high=false：标准 SPI CS 低有效；true：诊断反相。旧板扩展器 CS 路径。 */
static esp_err_t board_ch390_bitbang_read_reg(int miso, int mosi, int sclk, uint8_t reg, uint8_t *out,
                                              bool cs_active_high)
{
    if (out == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    const uint8_t opcode = (uint8_t)(reg & 0x7Fu);
    uint8_t data = 0;

    esp_err_t ret = board_io_expander_ch390_cs_set(!cs_active_high);
    if (ret != ESP_OK) {
        return ret;
    }
    esp_rom_delay_us(BOARD_ETH_CS_SETUP_US);

    for (int phase = 0; phase < 2; phase++) {
        const uint8_t txb = (phase == 0) ? opcode : 0x00;
        uint8_t rxb = 0;
        for (int bit = 7; bit >= 0; bit--) {
            gpio_set_level((gpio_num_t)mosi, (txb >> bit) & 1);
            esp_rom_delay_us(1);
            gpio_set_level((gpio_num_t)sclk, 1);
            esp_rom_delay_us(1);
            rxb = (uint8_t)((rxb << 1) | (gpio_get_level((gpio_num_t)miso) & 1));
            gpio_set_level((gpio_num_t)sclk, 0);
            esp_rom_delay_us(1);
        }
        if (phase == 1) {
            data = rxb;
        }
    }

    esp_rom_delay_us(BOARD_ETH_CS_HOLD_US);
    (void)board_io_expander_ch390_cs_set(cs_active_high);
    *out = data;
    return ESP_OK;
}

static void board_ch390_log_expander_csr(const char *tag)
{
    esp_io_expander_handle_t exp = board_io_expander_get();
    if (exp == NULL) {
        ESP_LOGW(TAG, "CH390 %s: expander null", tag);
        return;
    }
    uint32_t levels = 0;
    if (esp_io_expander_get_level(exp, BOARD_IO_EXP_CH390_INT | BOARD_IO_EXP_CH390_RST, &levels) != ESP_OK) {
        ESP_LOGW(TAG, "CH390 %s: get_level failed", tag);
        return;
    }
    const int irq = (levels & BOARD_IO_EXP_CH390_INT) ? 1 : 0;
    const int rst = (levels & BOARD_IO_EXP_CH390_RST) ? 1 : 0;
    ESP_LOGI(TAG, "CH390 %s: expander INT(P0.5)=%d RST(P0.7)=%d", tag, irq, rst);
}

static bool board_ch390_try_vid_pair(int miso, int mosi, int sclk, bool cs_active_high, const char *label)
{
    uint8_t vidl = 0xFF, vidh = 0xFF;
    esp_err_t e0 = board_ch390_bitbang_read_reg(miso, mosi, sclk, 0x28, &vidl, cs_active_high);
    esp_err_t e1 = board_ch390_bitbang_read_reg(miso, mosi, sclk, 0x29, &vidh, cs_active_high);
    const bool ok = board_ch390_vid_ok(vidl, vidh);
    ESP_LOGI(TAG, "CH390 bitbang[%s] VID=%02X%02X %s MISO=%d MOSI=%d SCLK=%d cs_act_hi=%d err=%s/%s",
             label, vidh, vidl, ok ? "OK" : "FAIL", miso, mosi, sclk, (int)cs_active_high,
             esp_err_to_name(e0), esp_err_to_name(e1));
    return ok;
}

/**
 * 位带穷举：标准脚序 / MOSI↔MISO 对调 / CS 极性反相。
 * 成功时写入 s_eth_swap_miso_mosi / s_eth_cs_active_high 供后续 SPI 使用。
 * 全失败 → 电路（供电/RST/CS/MISO）或脚位与实物不符。
 */
static bool board_ch390_gpio_probe_vid(int miso, int mosi, int sclk)
{
    s_eth_swap_miso_mosi = false;
    s_eth_cs_active_high = false;

    gpio_config_t io_cfg = {
        .pin_bit_mask = (1ULL << mosi) | (1ULL << sclk),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config_t in_cfg = {
        .pin_bit_mask = (1ULL << miso),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&io_cfg) != ESP_OK || gpio_config(&in_cfg) != ESP_OK) {
        ESP_LOGW(TAG, "CH390 GPIO probe: gpio_config failed");
        return false;
    }
    gpio_set_level((gpio_num_t)mosi, 0);
    gpio_set_level((gpio_num_t)sclk, 0);

    (void)board_io_expander_ch390_cs_set(false);
    board_ch390_log_expander_csr("pre-reset");
#if CONFIG_BOARD_ETH_CH390_RST_VIA_IO_EXPANDER
    (void)board_io_expander_ch390_reset_pulse();
#else
    vTaskDelay(pdMS_TO_TICKS(50));
#endif
    board_ch390_log_expander_csr("post-reset");

    const int miso_idle_cs_hi = gpio_get_level((gpio_num_t)miso);
    (void)board_io_expander_ch390_cs_set(true);
    esp_rom_delay_us(BOARD_ETH_CS_SETUP_US);
    const int miso_idle_cs_lo = gpio_get_level((gpio_num_t)miso);
    (void)board_io_expander_ch390_cs_set(false);
    ESP_LOGI(TAG, "CH390 MISO idle: CS_hi=%d CS_lo=%d (悬空常漂，短GND=0)", miso_idle_cs_hi, miso_idle_cs_lo);

    if (board_ch390_try_vid_pair(miso, mosi, sclk, false, "std")) {
        ESP_LOGI(TAG, "CH390 bitbang OK: 默认脚序 + CS 低有效");
        goto probe_done_ok;
    }
    if (board_ch390_try_vid_pair(miso, mosi, sclk, true, "cs_inv")) {
        s_eth_cs_active_high = true;
        ESP_LOGW(TAG, "CH390 bitbang OK: 需 CS 高有效 — 将自动适配");
        goto probe_done_ok;
    }

    gpio_config_t swap_out = {
        .pin_bit_mask = (1ULL << miso) | (1ULL << sclk),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config_t swap_in = {
        .pin_bit_mask = (1ULL << mosi),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    if (gpio_config(&swap_out) == ESP_OK && gpio_config(&swap_in) == ESP_OK) {
        gpio_set_level((gpio_num_t)miso, 0);
        gpio_set_level((gpio_num_t)sclk, 0);
        if (board_ch390_try_vid_pair(mosi, miso, sclk, false, "swap_miso_mosi")) {
            s_eth_swap_miso_mosi = true;
            ESP_LOGW(TAG, "CH390 bitbang OK: 需对调 MISO/MOSI — 将自动适配");
            goto probe_done_ok;
        }
        if (board_ch390_try_vid_pair(mosi, miso, sclk, true, "swap+cs_inv")) {
            s_eth_swap_miso_mosi = true;
            s_eth_cs_active_high = true;
            ESP_LOGW(TAG, "CH390 bitbang OK: 对调 MISO/MOSI + CS 高有效 — 将自动适配");
            goto probe_done_ok;
        }
    }

    ESP_LOGE(TAG,
             "CH390 判定为硬件无响应（非 SPI 驱动问题）：查 3V3 供电、P0.5 CS、P0.7 RST、"
             "GPIO1 MISO / GPIO2 MOSI / GPIO42 SCLK 与芯片焊接");
    gpio_reset_pin((gpio_num_t)miso);
    gpio_reset_pin((gpio_num_t)mosi);
    gpio_reset_pin((gpio_num_t)sclk);
    (void)board_io_expander_ch390_cs_set(false);
    return false;

probe_done_ok:
    gpio_reset_pin((gpio_num_t)miso);
    gpio_reset_pin((gpio_num_t)mosi);
    gpio_reset_pin((gpio_num_t)sclk);
    (void)board_io_expander_ch390_cs_set(false);
    return true;
}
#endif /* CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER */

static void *board_ch390_spi_init(const void *cfg)
{
    const eth_ch390_config_t *ch390_cfg = (const eth_ch390_config_t *)cfg;
    board_ch390_spi_ctx_t *ctx = calloc(1, sizeof(board_ch390_spi_ctx_t));
    if (ctx == NULL) {
        return NULL;
    }

    spi_device_interface_config_t devcfg = *(ch390_cfg->spi_devcfg);
    devcfg.spics_io_num = -1;
    /* opcode 放数据相位，与位带一致；片选由软件拉（GPIO 或扩展器）。 */
    devcfg.command_bits = 0;
    devcfg.address_bits = 0;

    if (spi_bus_add_device(ch390_cfg->spi_host_id, &devcfg, &ctx->hdl) != ESP_OK) {
        free(ctx);
        return NULL;
    }

    ctx->cs_gpio = s_soft_cs_gpio;
    ctx->lock = xSemaphoreCreateMutex();
    ctx->tx = heap_caps_malloc(BOARD_ETH_SPI_MAX_XFER, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    ctx->rx = heap_caps_malloc(BOARD_ETH_SPI_MAX_XFER, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (ctx->lock == NULL || ctx->tx == NULL || ctx->rx == NULL) {
        spi_bus_remove_device(ctx->hdl);
        if (ctx->lock) {
            vSemaphoreDelete(ctx->lock);
        }
        heap_caps_free(ctx->tx);
        heap_caps_free(ctx->rx);
        free(ctx);
        return NULL;
    }

#if !CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    if (ctx->cs_gpio >= 0) {
        gpio_config_t cs_cfg = {
            .pin_bit_mask = 1ULL << (unsigned)ctx->cs_gpio,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        (void)gpio_config(&cs_cfg);
        gpio_set_level((gpio_num_t)ctx->cs_gpio, s_eth_cs_active_high ? 0 : 1);
        ESP_LOGI(TAG, "CH390 soft SPI CS=GPIO%d", ctx->cs_gpio);
    }
#endif
    return ctx;
}

static esp_err_t board_ch390_spi_deinit(void *spi_ctx)
{
    board_ch390_spi_ctx_t *ctx = (board_ch390_spi_ctx_t *)spi_ctx;
    if (ctx == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    spi_bus_remove_device(ctx->hdl);
    if (ctx->lock) {
        vSemaphoreDelete(ctx->lock);
    }
    heap_caps_free(ctx->tx);
    heap_caps_free(ctx->rx);
    free(ctx);
    return ESP_OK;
}

static esp_err_t board_ch390_spi_xfer(void *spi_ctx, uint32_t cmd, uint32_t addr, const void *tx, void *rx,
                                      uint32_t len)
{
    board_ch390_spi_ctx_t *ctx = (board_ch390_spi_ctx_t *)spi_ctx;
    if (ctx == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (len > BOARD_ETH_SPI_MAX_XFER) {
        return ESP_ERR_INVALID_SIZE;
    }
    if (s_eth_traffic_paused && !s_spi_mgmt_allow) {
        return ESP_ERR_INVALID_STATE;
    }
    if (!s_spi_mgmt_allow && !board_eth_heap_ok_for_spi_xfer()) {
        if (s_eth_started) {
            board_eth_soft_pause("int heap low");
        }
        return ESP_ERR_NO_MEM;
    }
    if (xSemaphoreTake(ctx->lock, pdMS_TO_TICKS(50)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }

    /* opcode：bit7=1 写 / 0 读，bit6:0 = 寄存器地址 */
    const uint8_t opcode = (uint8_t)(((cmd & 1u) << 7) | (addr & 0x7Fu));
    if (len + 1 > BOARD_ETH_SPI_MAX_XFER) {
        xSemaphoreGive(ctx->lock);
        return ESP_ERR_INVALID_SIZE;
    }

    uint8_t *txb = ctx->tx;
    uint8_t *rxb = ctx->rx;
    txb[0] = opcode;
    if (tx != NULL && len > 0) {
        memcpy(txb + 1, tx, len);
    } else if (len > 0) {
        memset(txb + 1, 0, len);
    }
    memset(rxb, 0, len + 1);

    esp_err_t ret = board_ch390_soft_cs_set(ctx->cs_gpio, true);
    if (ret != ESP_OK) {
        xSemaphoreGive(ctx->lock);
        return ret;
    }
    esp_rom_delay_us(BOARD_ETH_CS_SETUP_US);

    spi_transaction_t trans = {
        .length = 8 * (len + 1),
        .rxlength = 8 * (len + 1),
        .tx_buffer = txb,
        .rx_buffer = rxb,
    };
    ret = spi_device_polling_transmit(ctx->hdl, &trans);
    esp_rom_delay_us(BOARD_ETH_CS_HOLD_US);
    (void)board_ch390_soft_cs_set(ctx->cs_gpio, false);

    if (ret == ESP_OK && rx != NULL && len > 0) {
        memcpy(rx, rxb + 1, len);
    }
    if (ret != ESP_OK) {
        s_spi_xfer_err_count++;
        if (!s_eth_log_muted && (s_spi_xfer_err_count % 16u) == 1u) {
            ESP_LOGW(TAG, "CH390 SPI xfer len=%lu: %s (#%lu)", (unsigned long)len, esp_err_to_name(ret),
                     (unsigned long)s_spi_xfer_err_count);
        }
    } else if (!s_eth_log_muted && rx != NULL && len == 1 && (addr == 0x28 || addr == 0x29)) {
        ESP_LOGI(TAG, "CH390 SPI reg=0x%02X opcode=0x%02X rx0=0x%02X data=0x%02X",
                 (unsigned)addr, opcode, rxb[0], rxb[1]);
    }

    xSemaphoreGive(ctx->lock);
    return ret;
}

static esp_err_t board_ch390_spi_write(void *spi_ctx, uint32_t cmd, uint32_t addr, const void *value, uint32_t len)
{
    return board_ch390_spi_xfer(spi_ctx, cmd, addr, value, NULL, len);
}

static esp_err_t board_ch390_spi_read(void *spi_ctx, uint32_t cmd, uint32_t addr, void *value, uint32_t len)
{
    return board_ch390_spi_xfer(spi_ctx, cmd, addr, NULL, value, len);
}

#endif /* BOARD_ETH_USE_SOFT_SPI */

static void board_eth_got_ip_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    if (id != IP_EVENT_ETH_GOT_IP || data == NULL) {
        return;
    }

    ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
    ESP_LOGI(TAG, "IP_EVENT_ETH_GOT_IP: " IPSTR, IP2STR(&ev->ip_info.ip));

    /* 双网同时在线时强制默认路由走以太网（有线优先）。 */
    if (s_eth_netif != NULL) {
        (void)esp_netif_set_default_netif(s_eth_netif);
    }

    uint8_t mac[6] = {0};
    char mac_str[18] = {0};
    char ip_str[16] = {0};

    if (s_eth_netif != NULL && esp_netif_get_mac(s_eth_netif, mac) == ESP_OK) {
        snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }

    snprintf(ip_str, sizeof(ip_str), IPSTR, IP2STR(&ev->ip_info.ip));
    ui_runtime_set_network_info(mac_str[0] ? mac_str : NULL, ip_str);

#if APP_FEATURE_MQTT
    (void)wifi_bemfa_client_start();
#endif
#if APP_FEATURE_HA_MQTT
    (void)wifi_ha_mqtt_client_start();
#endif
}

static void board_eth_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    (void)base;
    (void)data;
    switch (id) {
    case ETHERNET_EVENT_CONNECTED:
        ESP_LOGI(TAG, "ETH link up");
        s_eth_link_up = true;
        if (s_eth_netif != NULL) {
            (void)esp_netif_dhcpc_stop(s_eth_netif);
            (void)esp_netif_dhcpc_start(s_eth_netif);
        }
        break;
    case ETHERNET_EVENT_DISCONNECTED:
        ESP_LOGW(TAG, "ETH link down");
        s_eth_link_up = false;
        break;
    default:
        break;
    }
}

static esp_err_t board_eth_ensure_gpio_isr_service(void)
{
    static bool s_gpio_isr_ready = false;
    if (s_gpio_isr_ready) {
        return ESP_OK;
    }
    esp_err_t err = gpio_install_isr_service(0);
    if (err == ESP_OK || err == ESP_ERR_INVALID_STATE) {
        s_gpio_isr_ready = true;
        return ESP_OK;
    }
    return err;
}

static void board_eth_set_ch390_log_muted(bool mute)
{
    if (mute == s_eth_log_muted) {
        return;
    }
    s_eth_log_muted = mute;
    esp_log_level_t level = mute ? ESP_LOG_NONE : ESP_LOG_ERROR;
    esp_log_level_set("ch390.mac", level);
    esp_log_level_set("ch390.phy", level);
}

static void board_eth_soft_pause(const char *why)
{
    if (s_eth_traffic_paused) {
        return;
    }
    s_eth_traffic_paused = true;
    board_eth_set_ch390_log_muted(true);
    if (why != NULL) {
        TickType_t now = xTaskGetTickCount();
        if (now - s_spi_skip_log_tick >= pdMS_TO_TICKS(30000)) {
            s_spi_skip_log_tick = now;
            ESP_LOGW(TAG, "CH390 soft pause: %s", why);
        }
    }
}

static void board_eth_stop_driver(void)
{
    if (s_eth_hdl == NULL || !s_eth_started) {
        return;
    }
    if (!board_eth_heap_ok_for_spi_xfer()) {
        ESP_LOGW(TAG, "esp_eth_stop deferred: int heap %lu B",
                 (unsigned long)esp_get_free_internal_heap_size());
        s_eth_traffic_paused = true;
        board_eth_set_ch390_log_muted(true);
        return;
    }
    s_spi_mgmt_allow = true;
    esp_err_t err = esp_eth_stop(s_eth_hdl);
    s_spi_mgmt_allow = false;
    if (err == ESP_OK) {
        s_eth_started = false;
        board_eth_set_ch390_log_muted(true);
    } else {
        ESP_LOGW(TAG, "esp_eth_stop: %s (soft pause)", esp_err_to_name(err));
        s_eth_traffic_paused = true;
        board_eth_set_ch390_log_muted(true);
    }
}

static esp_err_t board_eth_start_driver(void)
{
    if (s_eth_hdl == NULL || s_eth_started) {
        return ESP_OK;
    }
    if (!board_eth_heap_ok_for_start()) {
        return ESP_ERR_NO_MEM;
    }
    s_spi_mgmt_allow = true;
    esp_err_t err = esp_eth_start(s_eth_hdl);
    s_spi_mgmt_allow = false;
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "esp_eth_start: %s", esp_err_to_name(err));
        return err;
    }
    s_eth_started = true;
    board_eth_set_ch390_log_muted(false);
    return ESP_OK;
}

bool board_ethernet_ch390_is_ready(void)
{
    return s_eth_hdl != NULL;
}

bool board_ethernet_ch390_is_started(void)
{
    return s_eth_started && !s_eth_traffic_paused;
}

bool board_ethernet_ch390_link_up(void)
{
    return s_eth_link_up && board_ethernet_ch390_is_started();
}

bool board_ethernet_ch390_get_ip(char *buf, size_t buf_len)
{
    if (!buf || buf_len == 0) {
        return false;
    }
    buf[0] = '\0';
    if (s_eth_netif == NULL) {
        return false;
    }
    esp_netif_ip_info_t info;
    if (esp_netif_get_ip_info(s_eth_netif, &info) != ESP_OK || info.ip.addr == 0) {
        return false;
    }
    snprintf(buf, buf_len, IPSTR, IP2STR(&info.ip));
    return true;
}

bool board_ethernet_ch390_get_link_info(int *mbps, bool *full_duplex, bool *link_up)
{
    const bool up = s_eth_link_up && s_eth_hdl != NULL;
    if (link_up != NULL) {
        *link_up = up;
    }
    if (mbps != NULL) {
        *mbps = 0;
    }
    if (full_duplex != NULL) {
        *full_duplex = false;
    }
    if (s_eth_hdl == NULL) {
        return false;
    }

    eth_speed_t speed = ETH_SPEED_10M;
    eth_duplex_t duplex = ETH_DUPLEX_HALF;
    if (esp_eth_ioctl(s_eth_hdl, ETH_CMD_G_SPEED, &speed) == ESP_OK && mbps != NULL) {
        *mbps = (speed == ETH_SPEED_100M) ? 100 : 10;
    }
    if (esp_eth_ioctl(s_eth_hdl, ETH_CMD_G_DUPLEX_MODE, &duplex) == ESP_OK && full_duplex != NULL) {
        *full_duplex = (duplex == ETH_DUPLEX_FULL);
    }
    return up;
}

esp_err_t board_ethernet_ch390_init(void)
{
    if (s_eth_hdl != NULL) {
        return ESP_OK;
    }
    if (s_eth_hw_dead) {
        return ESP_ERR_INVALID_VERSION;
    }

    if (esp_get_free_internal_heap_size() < BOARD_ETH_INIT_MIN_INT_HEAP) {
        board_eth_log_heap("CH390 init skipped");
        return ESP_ERR_NO_MEM;
    }
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < BOARD_ETH_INIT_MIN_LARGEST) {
        board_eth_log_heap("CH390 init skipped (fragmented)");
        return ESP_ERR_NO_MEM;
    }
    int miso = CONFIG_BOARD_ETH_CH390_SPI_MISO_PIN;
    int mosi = CONFIG_BOARD_ETH_CH390_SPI_MOSI_PIN;
    const int sclk = CONFIG_BOARD_ETH_CH390_SPI_SCLK_PIN;
#if !CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    const int cs = CONFIG_BOARD_ETH_CH390_SPI_CS_PIN;
#endif

    if (miso < 0 || mosi < 0 || sclk < 0) {
        ESP_LOGW(TAG, "CH390: SPI 数据脚未配置（MISO/MOSI/SCLK 为 -1），请在 menuconfig 填写");
        return ESP_ERR_NOT_SUPPORTED;
    }

#if CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    if (!CONFIG_BOARD_IO_EXPANDER_ENABLE) {
        ESP_LOGE(TAG, "CH390 CS on expander requires BOARD_IO_EXPANDER_ENABLE");
        return ESP_ERR_INVALID_STATE;
    }
#else
    if (cs < 0) {
        ESP_LOGW(TAG, "CH390: SPI CS GPIO 未配置，请在 menuconfig 填写或启用 expander CS");
        return ESP_ERR_NOT_SUPPORTED;
    }
#endif

#if CONFIG_BOARD_IO_EXPANDER_ENABLE
    esp_err_t exp_err = board_io_expander_init(NULL);
    if (exp_err != ESP_OK) {
        ESP_LOGE(TAG, "IO expander init: %s", esp_err_to_name(exp_err));
        return exp_err;
    }
#if CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    (void)board_io_expander_ch390_cs_set(false);
#endif
#if CONFIG_BOARD_ETH_CH390_RST_VIA_IO_EXPANDER
    ESP_RETURN_ON_ERROR(board_io_expander_ch390_reset_pulse(), TAG, "CH390 reset");
#endif
#endif

#if !CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    /* 新板：GPIO CS 位带确认芯片在线（CS=GPIO6，原 INT 脚） */
    if (!board_ch390_probe_vid_gpio_cs(cs, miso, mosi, sclk)) {
        s_eth_hw_dead = true;
        return ESP_ERR_INVALID_VERSION;
    }
#elif CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    if (!board_ch390_gpio_probe_vid(miso, mosi, sclk)) {
        s_eth_hw_dead = true;
        return ESP_ERR_INVALID_VERSION;
    }
#endif

#if defined(CONFIG_BOARD_ETH_CH390_INT_VIA_IO_EXPANDER) && CONFIG_BOARD_ETH_CH390_INT_VIA_IO_EXPANDER
    const int int_gpio = -1; /* INT 在 P0.5，走轮询 */
#elif defined(CONFIG_BOARD_ETH_CH390_INT_PIN)
    const int int_gpio = CONFIG_BOARD_ETH_CH390_INT_PIN;
#if CONFIG_BOARD_ETH_CH390_INT_PIN >= 0
    {
        gpio_config_t int_cfg = {
            .pin_bit_mask = 1ULL << CONFIG_BOARD_ETH_CH390_INT_PIN,
            .mode = GPIO_MODE_INPUT,
            .pull_up_en = GPIO_PULLUP_ENABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        (void)gpio_config(&int_cfg);
    }
#endif
#else
    const int int_gpio = -1;
#endif

    if (s_eth_swap_miso_mosi) {
        const int tmp = miso;
        miso = mosi;
        mosi = tmp;
        ESP_LOGW(TAG, "CH390 SPI pins swapped: MISO=%d MOSI=%d SCLK=%d", miso, mosi, sclk);
    }

    spi_bus_config_t buscfg = {
        .mosi_io_num = mosi,
        .miso_io_num = miso,
        .sclk_io_num = sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = BOARD_ETH_SPI_MAX_XFER,
    };

    esp_err_t err = spi_bus_initialize(BOARD_ETH_SPI_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "spi_bus_initialize: %s", esp_err_to_name(err));
        return err;
    }

    /* 软件 CS + opcode 数据相位（与位带一致）；CS=GPIO6，勿与旧 INT 配置混淆 */
#if !CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
    s_soft_cs_gpio = cs;
#else
    s_soft_cs_gpio = -1;
#endif

    spi_device_interface_config_t spi_devcfg = {
        .command_bits = 1, /* 被 soft init 清零；占位满足 DEFAULT_CONFIG */
        .address_bits = 7,
        .mode = 0,
        .clock_speed_hz = CONFIG_BOARD_ETH_CH390_SPI_CLOCK_MHZ * 1000 * 1000,
        .spics_io_num = -1,
        .queue_size = 16,
    };

    eth_ch390_config_t ch390_cfg = ETH_CH390_DEFAULT_CONFIG(BOARD_ETH_SPI_HOST, &spi_devcfg);
    ch390_cfg.int_gpio_num = int_gpio;
    if (int_gpio < 0) {
        ch390_cfg.poll_period_ms = CONFIG_BOARD_ETH_CH390_POLL_PERIOD_MS;
        ESP_LOGI(TAG, "CH390 RX poll %dms (INT on expander P0.5 or unset)",
                 CONFIG_BOARD_ETH_CH390_POLL_PERIOD_MS);
    } else {
        ESP_RETURN_ON_ERROR(board_eth_ensure_gpio_isr_service(), TAG, "GPIO ISR service");
    }

    ch390_cfg.custom_spi_driver.config = &ch390_cfg;
    ch390_cfg.custom_spi_driver.init = board_ch390_spi_init;
    ch390_cfg.custom_spi_driver.deinit = board_ch390_spi_deinit;
    ch390_cfg.custom_spi_driver.read = board_ch390_spi_read;
    ch390_cfg.custom_spi_driver.write = board_ch390_spi_write;

    eth_mac_config_t mac_cfg = ETH_MAC_DEFAULT_CONFIG();
    mac_cfg.rx_task_stack_size = BOARD_ETH_RX_TASK_STACK;
    mac_cfg.rx_task_prio = tskIDLE_PRIORITY + 1;

    esp_eth_mac_t *mac = esp_eth_mac_new_ch390(&ch390_cfg, &mac_cfg);
    if (mac == NULL) {
        board_eth_log_heap("esp_eth_mac_new_ch390 failed");
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return ESP_FAIL;
    }

    eth_phy_config_t phy_cfg = ETH_PHY_DEFAULT_CONFIG();
    esp_eth_phy_t *phy = esp_eth_phy_new_ch390(&phy_cfg);
    if (phy == NULL) {
        ESP_LOGE(TAG, "esp_eth_phy_new_ch390 failed");
        (void)mac->del(mac);
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return ESP_FAIL;
    }

    esp_eth_config_t eth_cfg = ETH_DEFAULT_CONFIG(mac, phy);
    err = esp_eth_driver_install(&eth_cfg, &s_eth_hdl);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_eth_driver_install: %s", esp_err_to_name(err));
        (void)phy->del(phy);
        (void)mac->del(mac);
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        /* 位带已成功时勿永久锁死：多为 CS 路径问题，允许刷新重试 */
        if (err == ESP_ERR_INVALID_VERSION) {
            ESP_LOGW(TAG, "VID mismatch after soft SPI — 查 CS=GPIO6 / MISO / 复位");
        }
        return err;
    }

    esp_netif_config_t netif_cfg = ESP_NETIF_DEFAULT_ETH();
    s_eth_netif = esp_netif_new(&netif_cfg);
    if (s_eth_netif == NULL) {
        ESP_LOGE(TAG, "esp_netif_new failed");
        (void)esp_eth_driver_uninstall(s_eth_hdl);
        s_eth_hdl = NULL;
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return ESP_FAIL;
    }
    /* ESP-IDF 默认：WiFi STA route_prio=100，ETH=50 → 双网时走 WiFi。
     * 产测/墙面机期望有线优先：把以太网提到 150。 */
    (void)esp_netif_set_route_prio(s_eth_netif, 150);
    ESP_LOGI(TAG, "ETH route_prio=150 (prefer over WiFi STA)");

    s_eth_glue = esp_eth_new_netif_glue(s_eth_hdl);
    if (s_eth_glue == NULL) {
        ESP_LOGE(TAG, "esp_eth_new_netif_glue failed");
        esp_netif_destroy(s_eth_netif);
        s_eth_netif = NULL;
        (void)esp_eth_driver_uninstall(s_eth_hdl);
        s_eth_hdl = NULL;
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return ESP_FAIL;
    }

    err = esp_netif_attach(s_eth_netif, s_eth_glue);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_netif_attach: %s", esp_err_to_name(err));
        (void)esp_eth_del_netif_glue(s_eth_glue);
        s_eth_glue = NULL;
        esp_netif_destroy(s_eth_netif);
        s_eth_netif = NULL;
        (void)esp_eth_driver_uninstall(s_eth_hdl);
        s_eth_hdl = NULL;
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return err;
    }

    err = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_ETH_GOT_IP, board_eth_got_ip_handler, NULL,
                                            &s_eth_ip_inst);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "register ETH GOT_IP: %s", esp_err_to_name(err));
        esp_netif_destroy(s_eth_netif);
        s_eth_netif = NULL;
        (void)esp_eth_del_netif_glue(s_eth_glue);
        s_eth_glue = NULL;
        (void)esp_eth_driver_uninstall(s_eth_hdl);
        s_eth_hdl = NULL;
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return err;
    }

    err = esp_event_handler_instance_register(ETH_EVENT, ESP_EVENT_ANY_ID, board_eth_event_handler, NULL,
                                            &s_eth_event_inst);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "register ETH_EVENT: %s", esp_err_to_name(err));
    }

#if CONFIG_FRAME_ENABLE_UI_RUNTIME
    err = board_eth_start_driver();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_eth_start: %s", esp_err_to_name(err));
        (void)esp_eth_stop(s_eth_hdl);
        s_eth_started = false;
        esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_ETH_GOT_IP, s_eth_ip_inst);
        s_eth_ip_inst = NULL;
        esp_netif_destroy(s_eth_netif);
        s_eth_netif = NULL;
        (void)esp_eth_del_netif_glue(s_eth_glue);
        s_eth_glue = NULL;
        (void)esp_eth_driver_uninstall(s_eth_hdl);
        s_eth_hdl = NULL;
        (void)spi_bus_free(BOARD_ETH_SPI_HOST);
        return err;
    }
#else
    /* 测试台：仅安装驱动；WiFi/BLE 启动后再 esp_eth_start，避免共存 SPI 刷屏/崩溃 */
    board_eth_soft_pause("deferred until Tab");
#endif

    ESP_LOGI(TAG, "CH390 OK (SPI host=%d, INT=%s, CS=%s, RST=%s, dma=auto max_xfer=%u%s)",
             (int)BOARD_ETH_SPI_HOST,
#if defined(CONFIG_BOARD_ETH_CH390_INT_VIA_IO_EXPANDER) && CONFIG_BOARD_ETH_CH390_INT_VIA_IO_EXPANDER
             "expander P0.5 (poll)",
#elif defined(CONFIG_BOARD_ETH_CH390_INT_PIN) && CONFIG_BOARD_ETH_CH390_INT_PIN >= 0
             "MCU GPIO",
#else
             "poll",
#endif
#if CONFIG_BOARD_ETH_CH390_CS_VIA_IO_EXPANDER
             "expander",
#else
             "MCU GPIO",
#endif
#if CONFIG_BOARD_ETH_CH390_RST_VIA_IO_EXPANDER
             "expander P0.7",
#else
             "none",
#endif
             (unsigned)BOARD_ETH_SPI_MAX_XFER,
#if CONFIG_FRAME_ENABLE_UI_RUNTIME
             ", running");
#else
             ", deferred start)");
#endif
    return ESP_OK;
}

void board_ethernet_ch390_suspend_for_coexist(void)
{
    if (s_eth_hdl == NULL || !s_eth_started) {
        return;
    }
    if (board_eth_heap_ok_for_spi_xfer()) {
        board_eth_stop_driver();
    }
    board_eth_soft_pause("WiFi/BLE coexist");
}

void board_ethernet_ch390_clear_hw_fault(void)
{
    s_eth_hw_dead = false;
}

void board_ethernet_ch390_set_traffic_paused(bool paused)
{
    if (paused == s_eth_traffic_paused) {
        return;
    }
    s_eth_traffic_paused = paused;
    board_eth_set_ch390_log_muted(paused);
}

static TickType_t s_try_start_log_tick;

esp_err_t board_ethernet_ch390_try_start(void)
{
    if (s_eth_hdl == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (s_eth_started && !s_eth_traffic_paused) {
        return ESP_OK;
    }
    if (!board_eth_heap_ok_for_start()) {
        const TickType_t now = xTaskGetTickCount();
        if (now - s_try_start_log_tick >= pdMS_TO_TICKS(30000)) {
            s_try_start_log_tick = now;
            board_eth_log_heap("try_start blocked");
        }
        return ESP_ERR_NO_MEM;
    }
    s_eth_traffic_paused = false;
    board_eth_set_ch390_log_muted(false);

    const esp_err_t err = board_eth_start_driver();
    if (err == ESP_OK) {
        if (s_eth_netif != NULL) {
            (void)esp_netif_dhcpc_start(s_eth_netif);
        }
        ESP_LOGI(TAG, "CH390 started");
    } else {
        board_eth_log_heap("try_start failed");
    }
    return err;
}

#else /* CH390 disabled */

esp_err_t board_ethernet_ch390_init(void)
{
    return ESP_OK;
}

void board_ethernet_ch390_set_traffic_paused(bool paused)
{
    (void)paused;
}

esp_err_t board_ethernet_ch390_try_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

void board_ethernet_ch390_suspend_for_coexist(void)
{
}

void board_ethernet_ch390_clear_hw_fault(void)
{
}

bool board_ethernet_ch390_is_ready(void)
{
    return false;
}

bool board_ethernet_ch390_is_started(void)
{
    return false;
}

bool board_ethernet_ch390_link_up(void)
{
    return false;
}

bool board_ethernet_ch390_get_ip(char *buf, size_t buf_len)
{
    if (buf && buf_len) {
        buf[0] = '\0';
    }
    return false;
}

bool board_ethernet_ch390_get_link_info(int *mbps, bool *full_duplex, bool *link_up)
{
    if (mbps) {
        *mbps = 0;
    }
    if (full_duplex) {
        *full_duplex = false;
    }
    if (link_up) {
        *link_up = false;
    }
    return false;
}

#endif
