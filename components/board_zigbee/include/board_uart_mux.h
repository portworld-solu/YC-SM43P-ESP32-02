#pragma once

/**
 * @file board_uart_mux.h
 * UART0 mux: Zigbee ↔ RS485 (GT4157 via NCA9555 GPIO_SW / P1.2).
 *
 * - RS485: GPIO_SW=0 → NO → FPC20 / half-duplex 485
 * - Zigbee: GPIO_SW=1 → NC → ZYZBP008 + RF_PWREN / ZY_RST
 *
 * Register a route callback so RS485 listeners pause while Zigbee owns UART0.
 */

#include "esp_err.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    BOARD_UART0_RS485 = 0,
    BOARD_UART0_ZIGBEE = 1,
} board_uart0_route_t;

typedef struct {
    bool power_zigbee;
    bool reset_zigbee;
    bool settle;
} board_uart0_switch_opt_t;

typedef void (*board_uart0_route_cb_t)(board_uart0_route_t route, void *user);

void board_uart0_set_route_callback(board_uart0_route_cb_t cb, void *user);

esp_err_t board_uart0_set_route(board_uart0_route_t route, const board_uart0_switch_opt_t *opt);

esp_err_t board_uart0_claim_zigbee(void);
esp_err_t board_uart0_claim_rs485(void);

board_uart0_route_t board_uart0_get_route(void);
bool board_uart0_is_zigbee(void);

#ifdef __cplusplus
}
#endif
