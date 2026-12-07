/**
 * @file app_zigbee_ash.h
 * @brief Silicon Labs ASH v2 framing (UART-EZSP) for ZYZBP008 NCP firmware.
 *
 * Board RX after nRST: 1A C1 02 02 9B 7B 7E == Cancel + RSTACK(V=2,C=2) (UG101 example).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

#define APP_ASH_FLAG   0x7Eu
#define APP_ASH_ESC    0x7Du
#define APP_ASH_XON    0x11u
#define APP_ASH_XOFF   0x13u
#define APP_ASH_SUB    0x18u
#define APP_ASH_CAN    0x1Au

#define APP_ASH_RST    0xC0u
#define APP_ASH_RSTACK 0xC1u
#define APP_ASH_ERROR  0xC2u

typedef enum {
    APP_ASH_FT_DATA = 0,
    APP_ASH_FT_ACK,
    APP_ASH_FT_NAK,
    APP_ASH_FT_RST,
    APP_ASH_FT_RSTACK,
    APP_ASH_FT_ERROR,
    APP_ASH_FT_UNKNOWN,
} app_ash_ftype_t;

typedef struct {
    app_ash_ftype_t type;
    uint8_t ctrl;
    uint8_t frm_num;
    uint8_t ack_num;
    bool re_tx;
    uint8_t data[128];
    size_t data_len;
} app_ash_frame_t;

uint16_t app_ash_crc(const uint8_t *data, size_t len);
void app_ash_randomize(uint8_t *data, size_t len);

/** Build wire bytes (may include leading CAN). Returns length or 0. */
size_t app_ash_build_rst(uint8_t *out, size_t out_cap);
size_t app_ash_build_ack(uint8_t *out, size_t out_cap, uint8_t ack_num, bool not_ready);
size_t app_ash_build_data(uint8_t *out, size_t out_cap, uint8_t frm_num, uint8_t ack_num,
                          bool re_tx, const uint8_t *ezsp, size_t ezsp_len);

/**
 * Feed UART bytes; when a complete frame is parsed, copies into `out` and returns true.
 * Escaping / cancel handled internally via `acc` state (caller keeps acc across calls).
 */
typedef struct {
    uint8_t buf[160];
    size_t len;
    bool esc;
    bool discard;
} app_ash_rx_t;

void app_ash_rx_reset(app_ash_rx_t *rx);
bool app_ash_rx_byte(app_ash_rx_t *rx, uint8_t b, app_ash_frame_t *out);

static inline bool app_ash_ctrl_is_data(uint8_t c)
{
    return (c & 0x80u) == 0;
}

#ifdef __cplusplus
}
#endif
