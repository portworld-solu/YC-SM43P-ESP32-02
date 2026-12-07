/**
 * @file app_zigbee_map_config.h
 * @brief Zigbee 点表出厂 seed（可为空）。
 *
 * 产品路径：界面搜索入网后 bind 到房间；NVS 持久化（CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS）。
 * 若需编译期预绑定，取消注释并填写真实 short_addr / endpoint。
 */
#pragma once

#include "app_zigbee_map.h"

#if 0
#define APP_ZB_ROW(_room, _slot, _type, _enc, _addr, _ep)                      \
    {                                                                          \
        .enabled = true,                                                       \
        .room = (_room),                                                       \
        .slot = (_slot),                                                       \
        .type = (_type),                                                       \
        .short_addr = (_addr),                                                 \
        .endpoint = (_ep),                                                     \
        .profile = 0,                                                          \
        .poll = true,                                                          \
        .encode = (_enc),                                                      \
    }

static const app_zigbee_binding_t s_app_zigbee_map_seed[] = {
    /* APP_ZB_ROW(0, 0, HUB_W_ONOFF, APP_ZB_ENC_ONOFF, 0x1234, 1), */
};
#undef APP_ZB_ROW
#else
/** Empty seed: no factory bindings. */
static const app_zigbee_binding_t s_app_zigbee_map_seed[] = {0};
#endif
