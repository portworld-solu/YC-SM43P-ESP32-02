#pragma once
/**
 * @file app_bus_bridge.h
 * @brief UI ↔ Zigbee gateway bridge: queue writes, poll reads, refresh hub_model.
 *
 * LVGL callbacks must only call app_bus_bridge_notify_widget() (non-blocking).
 *
 * Backend: app_zigbee_map + app_zigbee_gw (replaces Modbus/RS485 transport).
 */

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "hub_model.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Start Zigbee worker + optional status poll. Idempotent. */
esp_err_t app_bus_bridge_start(void);

/**
 * After hub_model_* mutation for (room,slot): enqueue Zigbee write from map.
 * Safe in LVGL thread (queue send only).
 */
bool app_bus_bridge_notify_widget(int room, int slot);

/**
 * Like notify_widget, but force Zigbee endpoint.
 * @param ep_override 0 = use map binding endpoint (device-level fan-out if map ep=0).
 */
bool app_bus_bridge_notify_widget_ep(int room, int slot, uint8_t ep_override);

/** Push every controllable (non-sensor) widget in one room to Zigbee. */
bool app_bus_bridge_notify_room(int room);

/** Set all lights/plugs/fans/RGB in room on/off, then enqueue writes. */
bool app_bus_bridge_room_lights(int room, bool on);

/** After hub_model_apply_scene(): push all rooms' controllable widgets. */
bool app_bus_bridge_sync_scene(void);

/**
 * Manual write bypass map.
 * Zigbee: slave=endpoint, addr=short_addr, value=on(0/1) or level(0..100).
 */
bool app_bus_bridge_post_write(uint8_t slave, uint16_t addr, uint16_t value);

/** Enable/disable background poll (default on after start if map has poll rows). */
void app_bus_bridge_set_poll_enable(bool on);

/** Poll interval ms (default 2000). Call before or after start. */
void app_bus_bridge_set_poll_ms(uint32_t ms);

/**
 * Hold the air: skip status polls for at least `ms` (scene / room burst).
 * Safe from any task; extends an existing quiet window if longer.
 */
void app_bus_bridge_hold_air(uint32_t ms);

/**
 * Discovery helpers (non-UI): open join window, refresh join-event device table, bind.
 * Device table is filled by coordinator join notify (02/82), not a GLIST dump.
 * Safe to call from console / test code.
 */
esp_err_t app_bus_bridge_permit_join(uint8_t seconds);
esp_err_t app_bus_bridge_discover(void);
esp_err_t app_bus_bridge_bind(uint16_t short_addr, uint8_t ep, int room, int slot);
/** Classify + create widget in room + bind map (preferred for UI join flow). */
esp_err_t app_bus_bridge_bind_device(uint16_t short_addr, uint8_t ep, int room);
/**
 * Same as bind_device but force widget type (HUB_W_TYPE_COUNT = auto-classify).
 * Use when user picks 开关/调光/彩灯/… before assigning a room.
 */
esp_err_t app_bus_bridge_bind_device_as(uint16_t short_addr, uint8_t ep, int room,
                                        hub_wtype_t force_type);

/** Tool-style ops (queue → bus worker; safe from LVGL). */
esp_err_t app_bus_bridge_open_uart(void);
esp_err_t app_bus_bridge_query_eps(uint16_t short_addr);
esp_err_t app_bus_bridge_query_mac(uint16_t short_addr);
esp_err_t app_bus_bridge_query_simple(uint16_t short_addr, uint8_t ep);
/** Direct OnOff test control (mode: 0=off 1=on 2=toggle); queued, LVGL-safe. */
esp_err_t app_bus_bridge_ctrl_onoff(uint16_t short_addr, uint8_t ep, uint8_t mode);
/** Direct Level / Color — queued, LVGL-safe. ep=0 fans out. */
esp_err_t app_bus_bridge_ctrl_level(uint16_t short_addr, uint8_t ep, uint8_t level_0_100);
esp_err_t app_bus_bridge_ctrl_color_hs(uint16_t short_addr, uint8_t ep, uint8_t hue_0_254,
                                       uint8_t sat_0_254);
esp_err_t app_bus_bridge_ctrl_color_temp(uint16_t short_addr, uint8_t ep, uint16_t mireds);

/** Blink On/Off to visually identify a bulb (queued; LVGL-safe). */
esp_err_t app_bus_bridge_identify_blink(uint16_t short_addr, uint8_t ep, uint8_t times);

#ifdef __cplusplus
}
#endif
