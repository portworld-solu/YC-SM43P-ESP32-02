/**
 * @file board_eth.h
 * @brief CH390 SPI 以太网模块 — 对外公开 API
 *
 * 与 WiFi/BLE 存在射频/堆内存共存约束；测试台可在 Tab 内延迟 init。
 *
 * Kconfig：CONFIG_BOARD_ETH_CH390_ENABLE
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t board_eth_init(void);

/** 幂等初始化；测试台可延迟到以太网 Tab / 全测 ETH 阶段再调用。 */
esp_err_t board_eth_ensure_init(void);

/** 清除 init 失败退避（手动刷新以太网 Tab 时调用）。 */
void board_eth_clear_init_backoff(void);

/** 最近一次 init 状态/失败原因（UI 展示用字符串）。 */
const char *board_eth_init_hint(void);

bool board_eth_is_ready(void);
bool board_eth_is_started(void);

/** PHY 协商速率：10 或 100 Mbps。无链路返回 false。 */
bool board_eth_get_link_info(int *mbps, bool *full_duplex, bool *link_up);

typedef struct {
    bool pass;
    bool warn;
    int phy_mbps;
    bool full_duplex;
    uint32_t tx_kbps;
    char summary[96];
} board_eth_speed_result_t;

/** 后台测 PHY 速率 + UDP 吞吐（不阻塞 LVGL）。已在跑则返回 ESP_ERR_INVALID_STATE。 */
esp_err_t board_eth_speed_test_start(void);
bool board_eth_speed_test_busy(void);
bool board_eth_speed_test_done(void);
void board_eth_speed_test_get(board_eth_speed_result_t *out);

/** WiFi/BLE 启动完成后调用（释放 CH390 暂停状态）。 */
void board_eth_on_radios_up(void);

#ifdef __cplusplus
}
#endif
