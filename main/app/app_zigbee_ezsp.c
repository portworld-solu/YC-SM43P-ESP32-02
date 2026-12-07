/**
 * @file app_zigbee_ezsp.c
 */
#include "app_zigbee_ezsp.h"

#include <string.h>

size_t ezsp_build_version_legacy(uint8_t *out, size_t cap, uint8_t seq, uint8_t desired_proto)
{
    if (out == NULL || cap < 4) {
        return 0;
    }
    out[0] = seq;
    out[1] = 0x00; /* command, idle sleep */
    out[2] = 0x00; /* VERSION */
    out[3] = desired_proto;
    return 4;
}

size_t ezsp_build_cmd(uint8_t *out, size_t cap, uint8_t seq, uint16_t frame_id,
                      const uint8_t *params, size_t params_len)
{
    if (out == NULL || cap < 5u + params_len) {
        return 0;
    }
    if (params_len > 0 && params == NULL) {
        return 0;
    }
    out[0] = seq;
    out[1] = 0x00; /* FC low: command */
    out[2] = 0x01; /* FC high: frameFormatVersion=1 */
    out[3] = (uint8_t)(frame_id & 0xFFu);
    out[4] = (uint8_t)((frame_id >> 8) & 0xFFu);
    if (params_len > 0) {
        memcpy(out + 5, params, params_len);
    }
    return 5u + params_len;
}

bool ezsp_parse(const uint8_t *data, size_t len, bool extended, ezsp_view_t *out)
{
    if (data == NULL || out == NULL || len < 3) {
        return false;
    }
    if (extended && len < 5) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->seq = data[0];
    out->fc_lo = data[1];
    out->is_response = (out->fc_lo & 0x80u) != 0;
    out->callback_pending = (out->fc_lo & 0x04u) != 0;
    out->is_async_callback = ((out->fc_lo >> 3) & 0x03u) == 0x02u;
    out->extended = extended;

    if (extended) {
        out->fc_hi = data[2];
        out->frame_id = (uint16_t)data[3] | ((uint16_t)data[4] << 8);
        out->params = data + 5;
        out->params_len = len - 5;
    } else {
        out->fc_hi = 0;
        out->frame_id = data[2];
        out->params = data + 3;
        out->params_len = len - 3;
    }
    return true;
}
