/**
 * @file app_zigbee_ash.c
 * @brief ASH v2 codec (UG101).
 */
#include "app_zigbee_ash.h"

#include <string.h>

uint16_t app_ash_crc(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    if (data == NULL) {
        return crc;
    }
    for (size_t i = 0; i < len; i++) {
        crc ^= (uint16_t)data[i] << 8;
        for (int b = 0; b < 8; b++) {
            if (crc & 0x8000u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc <<= 1;
            }
        }
    }
    return crc;
}

void app_ash_randomize(uint8_t *data, size_t len)
{
    uint8_t r = 0x42u;
    for (size_t i = 0; i < len; i++) {
        data[i] ^= r;
        if (r & 1u) {
            r = (uint8_t)((r >> 1) ^ 0xB8u);
        } else {
            r >>= 1;
        }
    }
}

static size_t stuff_byte(uint8_t *out, size_t pos, size_t cap, uint8_t b)
{
    const bool need = (b == APP_ASH_FLAG || b == APP_ASH_ESC || b == APP_ASH_XON || b == APP_ASH_XOFF ||
                       b == APP_ASH_SUB || b == APP_ASH_CAN);
    if (need) {
        if (pos + 2 > cap) {
            return 0;
        }
        out[pos++] = APP_ASH_ESC;
        out[pos++] = (uint8_t)(b ^ 0x20u);
        return pos;
    }
    if (pos + 1 > cap) {
        return 0;
    }
    out[pos++] = b;
    return pos;
}

static size_t build_stuffed(uint8_t *out, size_t out_cap, const uint8_t *raw, size_t raw_len)
{
    size_t pos = 0;
    for (size_t i = 0; i < raw_len; i++) {
        pos = stuff_byte(out, pos, out_cap, raw[i]);
        if (pos == 0 && i > 0) {
            return 0;
        }
        if (pos == 0) {
            return 0;
        }
    }
    if (pos + 1 > out_cap) {
        return 0;
    }
    out[pos++] = APP_ASH_FLAG;
    return pos;
}

size_t app_ash_build_rst(uint8_t *out, size_t out_cap)
{
    if (out == NULL || out_cap < 5) {
        return 0;
    }
    uint8_t raw[3] = {APP_ASH_RST};
    uint16_t c = app_ash_crc(raw, 1);
    raw[1] = (uint8_t)(c >> 8);
    raw[2] = (uint8_t)(c & 0xFF);
    /* Leading cancel (UG101). */
    out[0] = APP_ASH_CAN;
    size_t n = build_stuffed(out + 1, out_cap - 1, raw, 3);
    return n ? n + 1 : 0;
}

size_t app_ash_build_ack(uint8_t *out, size_t out_cap, uint8_t ack_num, bool not_ready)
{
    uint8_t raw[3];
    raw[0] = (uint8_t)(0x80u | (ack_num & 7u) | (not_ready ? 0x08u : 0));
    uint16_t c = app_ash_crc(raw, 1);
    raw[1] = (uint8_t)(c >> 8);
    raw[2] = (uint8_t)(c & 0xFF);
    return build_stuffed(out, out_cap, raw, 3);
}

size_t app_ash_build_data(uint8_t *out, size_t out_cap, uint8_t frm_num, uint8_t ack_num,
                          bool re_tx, const uint8_t *ezsp, size_t ezsp_len)
{
    if (out == NULL || ezsp == NULL || ezsp_len == 0 || ezsp_len > 120) {
        return 0;
    }
    uint8_t raw[132];
    raw[0] = (uint8_t)(((frm_num & 7u) << 4) | ((re_tx ? 1u : 0u) << 3) | (ack_num & 7u));
    memcpy(raw + 1, ezsp, ezsp_len);
    app_ash_randomize(raw + 1, ezsp_len);
    uint16_t c = app_ash_crc(raw, 1 + ezsp_len);
    raw[1 + ezsp_len] = (uint8_t)(c >> 8);
    raw[2 + ezsp_len] = (uint8_t)(c & 0xFF);
    return build_stuffed(out, out_cap, raw, 3 + ezsp_len);
}

void app_ash_rx_reset(app_ash_rx_t *rx)
{
    if (rx) {
        memset(rx, 0, sizeof(*rx));
    }
}

static bool parse_unstuffed(const uint8_t *raw, size_t n, app_ash_frame_t *out)
{
    if (n < 3 || out == NULL) {
        return false;
    }
    uint16_t expect = app_ash_crc(raw, n - 2);
    uint16_t got = (uint16_t)((raw[n - 2] << 8) | raw[n - 1]);
    if (expect != got) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->ctrl = raw[0];
    if (raw[0] == APP_ASH_RST) {
        out->type = APP_ASH_FT_RST;
    } else if (raw[0] == APP_ASH_RSTACK) {
        out->type = APP_ASH_FT_RSTACK;
        if (n >= 5) {
            out->data[0] = raw[1];
            out->data[1] = raw[2];
            out->data_len = 2;
        }
    } else if (raw[0] == APP_ASH_ERROR) {
        out->type = APP_ASH_FT_ERROR;
        if (n >= 5) {
            out->data[0] = raw[1];
            out->data[1] = raw[2];
            out->data_len = 2;
        }
    } else if ((raw[0] & 0xE0u) == 0x80u) {
        out->type = APP_ASH_FT_ACK;
        out->ack_num = raw[0] & 7u;
    } else if ((raw[0] & 0xE0u) == 0xA0u) {
        out->type = APP_ASH_FT_NAK;
        out->ack_num = raw[0] & 7u;
    } else if ((raw[0] & 0x80u) == 0) {
        out->type = APP_ASH_FT_DATA;
        out->frm_num = (raw[0] >> 4) & 7u;
        out->re_tx = (raw[0] & 0x08u) != 0;
        out->ack_num = raw[0] & 7u;
        size_t dlen = n - 3;
        if (dlen > sizeof(out->data)) {
            dlen = sizeof(out->data);
        }
        memcpy(out->data, raw + 1, dlen);
        app_ash_randomize(out->data, dlen);
        out->data_len = dlen;
    } else {
        out->type = APP_ASH_FT_UNKNOWN;
        return false;
    }
    return true;
}

bool app_ash_rx_byte(app_ash_rx_t *rx, uint8_t b, app_ash_frame_t *out)
{
    if (rx == NULL || out == NULL) {
        return false;
    }
    if (b == APP_ASH_CAN) {
        rx->len = 0;
        rx->esc = false;
        rx->discard = false;
        return false;
    }
    if (b == APP_ASH_SUB) {
        rx->discard = true;
        rx->len = 0;
        rx->esc = false;
        return false;
    }
    if (b == APP_ASH_XON || b == APP_ASH_XOFF) {
        return false;
    }
    if (b == APP_ASH_FLAG) {
        bool ok = false;
        if (!rx->discard && rx->len >= 3) {
            ok = parse_unstuffed(rx->buf, rx->len, out);
        }
        rx->len = 0;
        rx->esc = false;
        rx->discard = false;
        return ok;
    }
    if (rx->discard) {
        return false;
    }
    if (rx->esc) {
        b ^= 0x20u;
        rx->esc = false;
    } else if (b == APP_ASH_ESC) {
        rx->esc = true;
        return false;
    }
    if (rx->len < sizeof(rx->buf)) {
        rx->buf[rx->len++] = b;
    } else {
        rx->discard = true;
        rx->len = 0;
    }
    return false;
}
