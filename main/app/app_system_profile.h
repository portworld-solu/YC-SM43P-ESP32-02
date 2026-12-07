#pragma once

/**
 * @file app_system_profile.h
 * @brief Settings → 系统信息：本产品（YC-S3-02 Zigbee 网关）身份与功能表。
 *
 * 屏上只渲染：APP_SYS_PRODUCT_* + APP_SYS_FEATURE_TABLE（supported!=0）。
 * APP_SYS_CONFIG_TABLE 仅给二次开发改配置，不上屏。
 *
 * 本文件是 product/zb-gw 专用，不要抄 Hub SDK（RS485 默认）或第一代 395HSD 文案。
 */

#ifdef __cplusplus
extern "C" {
#endif

#define APP_SYS_PRODUCT_NAME "YC-S3-02 Zigbee Gateway"
#define APP_SYS_PRODUCT_SKU  "SM43P-02-ZBGW"
#define APP_SYS_BOARD_NAME   "YC-S3-02 (ESP32-S3 · 480×480)"
#define APP_SYS_DISPLAY      "ST7701 RGB + GT911"
#define APP_SYS_RELEASE_NOTE_ZH \
    "UART0 永久 Zigbee（ZYZBP008 · ASH/EZSP，可回落 0xFE）；与 RS485 互斥。"
#define APP_SYS_RELEASE_NOTE_EN \
    "UART0 owned by Zigbee (ZYZBP008 · ASH/EZSP, FE fallback); exclusive vs RS485."

typedef struct {
    const char *id;
    int supported; /**< 0 = 仅文档备注，屏上隐藏 */
    const char *note_zh;
    const char *note_en;
} app_sys_feature_row_t;

/**
 * id 必须与 hub_pages_life.c::sys_feature_built_in() 对得上。
 * HA/Bemfa 另受 APP_FEATURE_* 约束：未编入则整行隐藏。
 */
#define APP_SYS_FEATURE_TABLE                                                          \
    { "Zigbee GW", 1, "协调器 Host：建网 / 开窗 / 设备表 / ZCL",                      \
      "Coordinator host: form / permit-join / table / ZCL" },                          \
    { "UART0 Zigbee", 1, "上电 claim_zigbee；GT4157 → NC → ZYZBP008",               \
      "Boot claim_zigbee; GT4157 NC → ZYZBP008" },                                   \
    { "Wi-Fi STA", 1, "STA；云通道见 HA/Bemfa 开关", "STA; cloud via HA/Bemfa flags" }, \
    { "Ethernet CH390", 1, "CS=GPIO6；INT=NCA9555 P0.5 轮询（非第一代脚）",            \
      "CS=GPIO6; INT=NCA9555 P0.5 poll (not first-gen pins)" },                        \
    { "ALS/IR", 1, "Light FPC：环境光 + 近距/IR", "Light FPC: ALS + proximity/IR" },    \
    { "Climate AHT20", 1, "板载温湿度；设置可校准", "On-board T/RH; offset in Settings" }, \
    { "HA MQTT", 1, "仅 CONFIG_APP_FEATURE_HA_MQTT 编入时上屏",                         \
      "Shown only if HA MQTT compiled in" },                                           \
    { "Bemfa MQTT", 1, "仅 CONFIG_APP_FEATURE_MQTT 编入时上屏",                         \
      "Shown only if Bemfa compiled in" },                                             \
    { "BLE", 1, "可选蓝牙", "Optional BLE" },                                           \
    { "BLE Mesh", 1, "可选 Mesh", "Optional Mesh" },                                    \
    { "RS485/Modbus", 0, "本 SKU UART0 给网关；切 485 需停 Host",                       \
      "UART0 is Zigbee on this SKU; RS485 needs Host stopped" },                       \
    { "Engineer edit", 0, "CONFIG_HUB_UI_ENGINEER_EDIT 默认关",                         \
      "Engineer edit off by default" }

typedef struct {
    const char *area;
    const char *file;
    const char *hint_zh;
    const char *hint_en;
    int prio; /**< 0 = 先改这里 */
} app_sys_config_row_t;

#define APP_SYS_CONFIG_TABLE                                                                        \
    { "Zigbee map", "main/app/app_zigbee_map_config.h", "房间控件绑定（替代 Modbus 点表）",         \
      "Room widget binds (replaces Modbus map)", 0 },                                               \
    { "Zigbee persist", "NVS zb_gw + CONFIG_APP_ZIGBEE_MAP_PERSIST_NVS",                            \
      "主机设备表 + map 落盘", "Coordinator device table + map NVS", 0 },                          \
    { "UART0 mux", "components/board_zigbee", "board_uart0_claim_zigbee()；与 RS485 互斥",         \
      "board_uart0_claim_zigbee(); exclusive vs RS485", 0 },                                        \
    { "Board pins", "sdkconfig.board.yc_s3_02.defaults", "CH390 CS=GPIO6 / INT P0.5；ALS FPC",     \
      "CH390 CS=GPIO6 / INT P0.5; ALS FPC", 1 },                                                    \
    { "Theme", "main/app/app_ui_theme_select.h", "Hub 主题包", "Hub theme pack", 1 },                \
    { "Join SOP", "docs/ZIGBEE_GUIDE.md", "开窗入网 / 稳定性红线", "Permit-join / stability", 2 }

#ifdef __cplusplus
}
#endif
