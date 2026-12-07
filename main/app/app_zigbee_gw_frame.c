/**
 * @file app_zigbee_gw_frame.c
 * @brief Zhiyi 0xFE frame codec.
 */
#include "app_zigbee_gw_frame.h"

#include <string.h>

uint8_t app_zb_frame_xor(const uint8_t *msg, size_t len)
{
    uint8_t x = 0;
    if (msg == NULL) {
        return 0;
    }
    for (size_t i = 0; i < len; i++) {
        x ^= msg[i];
    }
    return x;
}

size_t app_zb_frame_build(uint8_t *out, size_t out_cap, uint8_t cmd0, uint8_t cmd1,
                          uint8_t addr_mode, uint16_t nwk_addr, uint8_t endpoint, uint8_t seq,
                          const uint8_t *data, size_t data_len)
{
    if (out == NULL) {
        return 0;
    }
    size_t total = APP_ZB_FRAME_HDR_SIZE + data_len + 1u; /* + XOR */
    if (total < APP_ZB_FRAME_MIN_LEN || total > APP_ZB_FRAME_MAX_LEN || total > out_cap) {
        return 0;
    }
    if (data_len > 0 && data == NULL) {
        return 0;
    }

    out[0] = APP_ZB_FRAME_HDR;
    out[1] = (uint8_t)total;
    out[2] = cmd0;
    out[3] = cmd1;
    out[4] = addr_mode;
    out[5] = (uint8_t)(nwk_addr & 0xFFu);
    out[6] = (uint8_t)((nwk_addr >> 8) & 0xFFu);
    out[7] = endpoint;
    out[8] = seq;
    if (data_len > 0) {
        memcpy(out + APP_ZB_FRAME_HDR_SIZE, data, data_len);
    }
    out[total - 1u] = app_zb_frame_xor(out, total - 1u);
    return total;
}

bool app_zb_frame_check(const uint8_t *buf, size_t buf_len, size_t *frame_len)
{
    if (buf == NULL || buf_len < APP_ZB_FRAME_MIN_LEN) {
        return false;
    }
    if (buf[0] != APP_ZB_FRAME_HDR) {
        return false;
    }
    uint8_t len = buf[1];
    if (len < APP_ZB_FRAME_MIN_LEN || len > APP_ZB_FRAME_MAX_LEN) {
        return false;
    }
    if (buf_len < (size_t)len) {
        return false;
    }
    uint8_t expect = app_zb_frame_xor(buf, (size_t)len - 1u);
    if (buf[len - 1u] != expect) {
        return false;
    }
    if (frame_len) {
        *frame_len = (size_t)len;
    }
    return true;
}

esp_err_t app_zb_frame_parse(const uint8_t *buf, size_t frame_len, app_zb_frame_view_t *out)
{
    if (out == NULL || !app_zb_frame_check(buf, frame_len, &frame_len)) {
        return ESP_ERR_INVALID_ARG;
    }
    out->cmd0 = buf[2];
    out->cmd1 = buf[3];
    out->addr_mode = buf[4];
    out->nwk_addr = (uint16_t)buf[5] | ((uint16_t)buf[6] << 8);
    out->endpoint = buf[7];
    out->seq = buf[8];
    if (frame_len > APP_ZB_FRAME_HDR_SIZE + 1u) {
        out->data = buf + APP_ZB_FRAME_HDR_SIZE;
        out->data_len = frame_len - APP_ZB_FRAME_HDR_SIZE - 1u;
    } else {
        out->data = NULL;
        out->data_len = 0;
    }
    return ESP_OK;
}
