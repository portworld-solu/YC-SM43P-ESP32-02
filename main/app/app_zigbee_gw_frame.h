/**
 * @file app_zigbee_gw_frame.h
 * @brief Build / parse Zhiyi 0xFE Zigbee UART frames.
 */

#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "app_zigbee_gw_proto.h"
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint8_t cmd0;
    uint8_t cmd1;
    uint8_t addr_mode;
    uint16_t nwk_addr;
    uint8_t endpoint;
    uint8_t seq;
    const uint8_t *data;
    size_t data_len;
} app_zb_frame_view_t;

/** XOR of first `len` bytes (manual zigbeeUartFrameCalcXOR). */
uint8_t app_zb_frame_xor(const uint8_t *msg, size_t len);

/**
 * Build a request frame into `out`.
 * @param out_cap  must be >= APP_ZB_FRAME_MAX_LEN
 * @return frame length, or 0 on error
 */
size_t app_zb_frame_build(uint8_t *out, size_t out_cap, uint8_t cmd0, uint8_t cmd1,
                          uint8_t addr_mode, uint16_t nwk_addr, uint8_t endpoint, uint8_t seq,
                          const uint8_t *data, size_t data_len);

/**
 * Validate buffer as a complete frame (header, len, XOR).
 * @param frame_len  total bytes in `buf` that form one frame (equals buf[1] when valid)
 */
bool app_zb_frame_check(const uint8_t *buf, size_t buf_len, size_t *frame_len);

/** Parse a validated frame into a view (data points into buf). */
esp_err_t app_zb_frame_parse(const uint8_t *buf, size_t frame_len, app_zb_frame_view_t *out);

/** CMD1 without local/remote flags. */
static inline uint8_t app_zb_cmd1_base(uint8_t cmd1)
{
    return (uint8_t)(cmd1 & APP_ZB_CMD1_BASE_MASK);
}

static inline bool app_zb_cmd1_is_local(uint8_t cmd1)
{
    return (cmd1 & APP_ZB_CMD1_LOCAL_ACK) != 0;
}

static inline bool app_zb_cmd1_is_remote(uint8_t cmd1)
{
    return (cmd1 & APP_ZB_CMD1_REMOTE) != 0;
}

#ifdef __cplusplus
}
#endif
