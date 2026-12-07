#include "board_eth.h"

#include "esp_err.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#if CONFIG_BOARD_ETH_CH390_ENABLE
#include "board_ethernet_ch390.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "lwip/sockets.h"

/* Weak stubs: main/app_coexist.c overrides when linked. Avoids archive order issues. */
__attribute__((weak)) void app_coexist_before_ethernet_work(void) {}
__attribute__((weak)) bool app_coexist_heap_ok_for_eth(void)
{
    return true;
}
__attribute__((weak)) void app_coexist_log_heap(const char *label)
{
    (void)label;
}

static const char *TAG = "board_eth";
static bool s_inited = false;
static bool s_hw_dead = false;
static int64_t s_init_retry_after_us = 0;
static char s_init_hint[96];

#define BOARD_ETH_INIT_MIN_INT_HEAP   6144u
#define BOARD_ETH_INIT_MIN_LARGEST    4096u
/** 非硬件死：偶发失败可再试；硬件死则永久停 */
#define BOARD_ETH_INIT_RETRY_US       (60 * 1000 * 1000LL)

static void board_eth_set_hint(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(s_init_hint, sizeof(s_init_hint), fmt, ap);
    va_end(ap);
}

static esp_err_t board_eth_try_resume(void)
{
    app_coexist_before_ethernet_work();
    if (!app_coexist_heap_ok_for_eth()) {
            app_coexist_log_heap("ETH resume blocked");
            board_eth_set_hint("堆不足(需≥1536B)，稍后重试");
        return ESP_ERR_NO_MEM;
    }
    const esp_err_t start_err = board_ethernet_ch390_try_start();
    if (start_err == ESP_OK) {
        board_eth_set_hint("运行中");
    } else {
        board_eth_set_hint("start: %s", esp_err_to_name(start_err));
    }
    return start_err;
}
#endif

esp_err_t board_eth_init(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    if (s_inited) {
        return ESP_OK;
    }
    esp_err_t err = board_ethernet_ch390_init();
    if (err == ESP_ERR_NOT_SUPPORTED) {
        ESP_LOGI(TAG, "CH390 disabled in sdkconfig");
        s_inited = true;
        board_eth_set_hint("未启用 CH390");
        return ESP_OK;
    }
    if (err == ESP_OK) {
        s_inited = true;
        board_eth_set_hint("OK (deferred start)");
    } else if (err == ESP_ERR_INVALID_VERSION) {
        /* 位带 OK 但驱动 VID 错时多为 CS 争用，允许刷新再探 */
        board_eth_set_hint("VID失败(查CS=GPIO6/SPI)");
    } else {
        board_eth_set_hint("%s", esp_err_to_name(err));
    }
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

void board_eth_clear_init_backoff(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    s_init_retry_after_us = 0;
    /* 人工「刷新」允许再探一次硬件 */
    s_hw_dead = false;
    board_ethernet_ch390_clear_hw_fault();
#endif
}

const char *board_eth_init_hint(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    return s_init_hint;
#else
    return "未编译";
#endif
}

esp_err_t board_eth_ensure_init(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    if (s_hw_dead) {
        board_eth_set_hint("硬件无响应(查供电/CS/RST/MISO)");
        return ESP_ERR_INVALID_VERSION;
    }
    if (s_inited) {
        if (board_ethernet_ch390_is_started()) {
            return ESP_OK;
        }
        return board_eth_try_resume();
    }

    const int64_t now = esp_timer_get_time();
    if (now < s_init_retry_after_us) {
        return ESP_ERR_INVALID_STATE;
    }

    const size_t int_free = esp_get_free_internal_heap_size();
    const size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
    if (int_free < BOARD_ETH_INIT_MIN_INT_HEAP || largest < BOARD_ETH_INIT_MIN_LARGEST) {
        board_eth_set_hint("init 堆不足 free=%u largest=%u", (unsigned)int_free, (unsigned)largest);
        return ESP_ERR_NO_MEM;
    }

    esp_err_t err = board_eth_init();
    if (err == ESP_OK) {
        return board_eth_try_resume();
    }

    if (err == ESP_ERR_INVALID_VERSION) {
        s_init_retry_after_us = now + BOARD_ETH_INIT_RETRY_US;
        ESP_LOGE(TAG, "init: VID 失败 — %s（点刷新可再探）", board_eth_init_hint());
        return err;
    }

    s_init_retry_after_us = now + BOARD_ETH_INIT_RETRY_US;
    ESP_LOGW(TAG, "init: %s (retry in 60s)", esp_err_to_name(err));
    return err;
#else
    return ESP_ERR_NOT_SUPPORTED;
#endif
}

bool board_eth_is_ready(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    return s_inited && board_ethernet_ch390_is_ready();
#else
    return false;
#endif
}

bool board_eth_is_started(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    return board_ethernet_ch390_is_started();
#else
    return false;
#endif
}

void board_eth_on_radios_up(void)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    /* Product path: keep ETH available after WiFi/BLE come up. */
    board_ethernet_ch390_set_traffic_paused(false);
    if (s_inited && board_ethernet_ch390_is_started()) {
        board_eth_set_hint("运行中");
    }
#else
    (void)0;
#endif
}

bool board_eth_get_link_info(int *mbps, bool *full_duplex, bool *link_up)
{
#if CONFIG_BOARD_ETH_CH390_ENABLE
    return board_ethernet_ch390_get_link_info(mbps, full_duplex, link_up);
#else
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
#endif
}

#if CONFIG_BOARD_ETH_CH390_ENABLE

#define ETH_SPEED_PKT_LEN     512
#define ETH_SPEED_PKT_COUNT   48
#define ETH_SPEED_TX_PORT     9   /* RFC 863 discard */

static volatile bool s_spd_busy;
static volatile bool s_spd_done;
static board_eth_speed_result_t s_spd;
static TaskHandle_t s_spd_task;

static void board_eth_speed_task(void *arg)
{
    (void)arg;
    board_eth_speed_result_t r = {0};
    int mbps = 0;
    bool duplex = false;
    bool link = false;
    (void)board_ethernet_ch390_get_link_info(&mbps, &duplex, &link);
    r.phy_mbps = mbps;
    r.full_duplex = duplex;

    esp_netif_t *n = esp_netif_get_handle_from_ifkey("ETH_DEF");
    esp_netif_ip_info_t ip = {0};
    const bool has_ip = (n != NULL && esp_netif_get_ip_info(n, &ip) == ESP_OK && ip.gw.addr != 0);

    if (!link) {
        snprintf(r.summary, sizeof(r.summary), "无链路(请插网线)");
        r.pass = false;
        r.warn = false;
    } else if (!has_ip) {
        snprintf(r.summary, sizeof(r.summary), "PHY %dM%s 无网关", mbps, duplex ? "全双工" : "半双工");
        r.pass = false;
        r.warn = true;
    } else {
        int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
        if (sock < 0) {
            snprintf(r.summary, sizeof(r.summary), "PHY %dM 套接字失败", mbps);
            r.warn = true;
        } else {
            int tos = 1;
            (void)setsockopt(sock, SOL_SOCKET, SO_BROADCAST, &tos, sizeof(tos));
            struct sockaddr_in dest = {
                .sin_family = AF_INET,
                .sin_port = htons(ETH_SPEED_TX_PORT),
                .sin_addr.s_addr = ip.gw.addr,
            };
            uint8_t pkt[ETH_SPEED_PKT_LEN];
            memset(pkt, 0xA5, sizeof(pkt));

            const int64_t t0 = esp_timer_get_time();
            size_t sent = 0;
            for (int i = 0; i < ETH_SPEED_PKT_COUNT; i++) {
                int ntx = sendto(sock, pkt, sizeof(pkt), 0, (struct sockaddr *)&dest, sizeof(dest));
                if (ntx > 0) {
                    sent += (size_t)ntx;
                }
            }
            const int64_t dt_us = esp_timer_get_time() - t0;
            close(sock);

            if (dt_us > 0 && sent > 0) {
                r.tx_kbps = (uint32_t)((sent * 8ULL * 1000ULL) / (uint32_t)dt_us); /* bits*1000/us = kbps */
            }
            snprintf(r.summary, sizeof(r.summary), "PHY %dM%s TX %u kbps",
                     mbps, duplex ? "全双工" : "半双工", (unsigned)r.tx_kbps);
            /* CH390 受 SPI 时钟限制，吞吐远低于 100M 也算通路正常 */
            r.pass = (mbps >= 100 && r.tx_kbps >= 200);
            r.warn = (mbps < 100) || (r.tx_kbps < 200);
            if (mbps >= 100 && r.tx_kbps >= 200) {
                r.warn = false;
            }
        }
    }

    s_spd = r;
    s_spd_done = true;
    s_spd_busy = false;
    s_spd_task = NULL;
    vTaskDeleteWithCaps(NULL);
}

esp_err_t board_eth_speed_test_start(void)
{
    if (s_spd_busy) {
        return ESP_ERR_INVALID_STATE;
    }
    memset(&s_spd, 0, sizeof(s_spd));
    s_spd_done = false;
    s_spd_busy = true;
    BaseType_t ok = xTaskCreateWithCaps(board_eth_speed_task, "eth_spd", 4096, NULL, 4,
                                        &s_spd_task, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (ok != pdPASS) {
        ok = xTaskCreateWithCaps(board_eth_speed_task, "eth_spd", 3072, NULL, 4,
                                 &s_spd_task, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    }
    if (ok != pdPASS) {
        s_spd_busy = false;
        snprintf(s_spd.summary, sizeof(s_spd.summary), "无法创建测速任务");
        s_spd_done = true;
        return ESP_ERR_NO_MEM;
    }
    return ESP_OK;
}

bool board_eth_speed_test_busy(void)
{
    return s_spd_busy;
}

bool board_eth_speed_test_done(void)
{
    return s_spd_done;
}

void board_eth_speed_test_get(board_eth_speed_result_t *out)
{
    if (out == NULL) {
        return;
    }
    *out = s_spd;
}

#else /* !ETHERNET */

esp_err_t board_eth_speed_test_start(void)
{
    return ESP_ERR_NOT_SUPPORTED;
}

bool board_eth_speed_test_busy(void)
{
    return false;
}

bool board_eth_speed_test_done(void)
{
    return true;
}

void board_eth_speed_test_get(board_eth_speed_result_t *out)
{
    if (out != NULL) {
        memset(out, 0, sizeof(*out));
        snprintf(out->summary, sizeof(out->summary), "未编译以太网");
    }
}

#endif

