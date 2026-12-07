#pragma once

#include "esp_err.h"
#include "board_uart_mux.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    bool mux_ok;
    bool power_ok;
    bool reset_ok;
    bool uart_ok;
    bool at_ok;
    int baud;
    char banner[96];
    char at_resp[96];
    char hint[96];
} board_zigbee_probe_result_t;

/**
 * 探测 ZYZBP008：claim Zigbee → 供电/复位 → 多波特率 AT。
 * @param keep_zigbee_mux true 则测完保持 Zigbee 路由；false 则恢复 RS485。
 */
esp_err_t board_zigbee_probe(board_zigbee_probe_result_t *out, bool keep_zigbee_mux);

/** @deprecated 请用 board_uart0_set_route / claim_* */
esp_err_t board_zigbee_select_mode(bool zigbee);
bool board_zigbee_is_selected(void);

#ifdef __cplusplus
}
#endif
