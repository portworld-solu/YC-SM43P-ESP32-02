/**
 * @file app_zigbee_ezsp.h
 * @brief EmberZNet EZSP helpers for NCP 7.4.x (protocol ≥ 8 / v13).
 *
 * After legacy `version`, all further commands use 2-byte Frame Control + Frame ID.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/** Frame IDs (LE on wire). */
#define EZSP_VERSION                 0x0000u
#define EZSP_ADD_ENDPOINT            0x0002u
#define EZSP_CALLBACK                0x0006u
#define EZSP_NO_CALLBACKS            0x0007u
#define EZSP_NETWORK_INIT            0x0017u
#define EZSP_NETWORK_STATE           0x0018u
#define EZSP_STACK_STATUS_HANDLER    0x0019u
#define EZSP_START_SCAN              0x001Au
#define EZSP_NETWORK_FOUND_HANDLER   0x001Bu
#define EZSP_SCAN_COMPLETE_HANDLER   0x001Cu
#define EZSP_LEAVE_NETWORK           0x0020u
#define EZSP_FORM_NETWORK            0x001Eu
#define EZSP_PERMIT_JOINING          0x0022u
#define EZSP_ENERGY_SCAN_RESULT_HANDLER 0x0048u
#define EZSP_SCAN_TYPE_ENERGY        0x00u
#define EZSP_SCAN_TYPE_ACTIVE        0x01u
#define EZSP_CHILD_JOIN_HANDLER      0x0023u /* end-device child join/leave */
#define EZSP_TRUST_CENTER_JOIN_HANDLER 0x0024u
#define EZSP_GET_EUI64               0x0026u
#define EZSP_GET_NODE_ID             0x0027u
#define EZSP_GET_NETWORK_PARAMETERS  0x0028u
#define EZSP_GET_PARENT_CHILD_PARAMETERS 0x0029u /* childCount + parentEui + parentId */
#define EZSP_SET_RADIO_POWER         0x0099u
#define EZSP_SEND_UNICAST            0x0034u
#define EZSP_SEND_BROADCAST          0x0036u
#define EZSP_MESSAGE_SENT_HANDLER    0x003Fu
#define EZSP_INCOMING_MESSAGE_HANDLER 0x0045u
#define EZSP_GET_CHILD_DATA          0x004Au     /* UG100 / bellows — NOT 0x29 */
#define EZSP_SET_CONFIGURATION_VALUE 0x0053u
#define EZSP_SET_POLICY              0x0055u
#define EZSP_SET_INITIAL_SECURITY_STATE 0x0068u
#define EZSP_CLEAR_TRANSIENT_LINK_KEYS  0x006Bu
#define EZSP_CLEAR_KEY_TABLE            0x00B1u /* clearKeyTable — z2m form path */
#define EZSP_SET_CONCENTRATOR           0x0010u /* many-to-one routes (HA/z2m) */
#define EZSP_GET_CURRENT_SECURITY_STATE 0x0069u
#define EZSP_GET_PERMIT_JOINING         0x011Fu /* bool: association permit in beacons */
#define EZSP_IMPORT_TRANSIENT_KEY       0x0111u /* secManImportTransientKey (EZSP≥12) */
#define EZSP_CONCENTRATOR_HIGH_RAM      0xFFF8u

#define EZSP_CONFIG_TRANSIENT_KEY_TIMEOUT_S 0x36u

/** ZDO (APS profile 0x0000) — mirror 知易工具 0203/0206/0501 语义 */
#define ZDO_PROFILE_ID               0x0000u
#define ZDO_IEEE_ADDR_REQ            0x0001u /* ≈ 知易 02/06 NWK→IEEE */
#define ZDO_SIMPLE_DESC_REQ          0x0004u /* ≈ 知易 02/04 */
#define ZDO_ACTIVE_EP_REQ            0x0005u /* ≈ 知易 02/03 */
#define ZDO_BIND_REQ                 0x0021u /* ≈ 知易绑定传感簇 */
#define ZDO_MGMT_PERMIT_JOINING_REQ  0x0036u /* ≈ 知易 02/01 广播开窗 */
#define ZDO_IEEE_ADDR_RSP            0x8001u
#define ZDO_SIMPLE_DESC_RSP          0x8004u
#define ZDO_ACTIVE_EP_RSP            0x8005u
#define ZDO_BIND_RSP                 0x8021u
#define HA_PROFILE_ID                0x0104u
#define ZCL_CLUSTER_BASIC            0x0000u
#define ZCL_CLUSTER_POWER            0x0001u /* Power Configuration — 知易传感器绑定 */
#define ZCL_CLUSTER_ONOFF            0x0006u /* ≈ 知易 05/01 */
#define ZCL_CLUSTER_LEVEL            0x0008u
#define ZCL_CLUSTER_TEMP             0x0402u /* Temperature Measurement */
#define ZCL_CLUSTER_HUMIDITY         0x0405u /* Relative Humidity */
#define ZCL_CLUSTER_OCCUPANCY        0x0406u /* Occupancy Sensing */
#define ZCL_CLUSTER_IAS_ZONE         0x0500u
#define ZCL_ATTR_IAS_CIE_ADDR        0x0010u /* IAS Zone: CIE IEEE — write within ~60s */
#define ZCL_ATTR_IAS_ZONE_TYPE       0x0001u
#define ZCL_ATTR_IAS_ZONE_STATUS     0x0002u
#define ZB_NWK_BROADCAST_ROUTERS     0xFFFCu

#define EZSP_CONFIG_MAX_END_DEVICE_CHILDREN 0x11u
#define EZSP_POLICY_TC_KEY_REQUEST   0x05u
#define EZSP_DECISION_ALLOW_TC_KEY_REQUESTS 0x51u /* allow when TC key requested */

#define EMBER_SUCCESS                0x00u
#define EMBER_INVALID_CALL           0x70u
#define EMBER_MAX_MESSAGE_LIMIT_REACHED 0x72u /* NCP TX buffer full — pace / retry */
#define EMBER_NOT_JOINED             0x93u
#define EMBER_NETWORK_UP             0x90u
#define EMBER_NETWORK_DOWN           0x91u
#define EMBER_NETWORK_OPENED         0x9Cu /* permit join window open */
#define EMBER_NETWORK_CLOSED         0x9Du
#define EMBER_SECURITY_STATE_NOT_SET 0xA8u
#define EMBER_NOT_FOUND              0xB6u

/** EmberInitialSecurityBitmask (bellows / EmberZNet 7.x) */
#define EMBER_STANDARD_SECURITY_MODE            0x0000u
#define EMBER_TRUST_CENTER_GLOBAL_LINK_KEY      0x0004u
#define EMBER_TRUST_CENTER_USES_HASHED_LINK_KEY 0x0084u /* EZSP≥5 hashed TCLK */
#define EMBER_HAVE_PRECONFIGURED_KEY            0x0100u
#define EMBER_HAVE_NETWORK_KEY                  0x0200u
#define EMBER_REQUIRE_ENCRYPTED_KEY             0x0800u
#define EMBER_NO_FRAME_COUNTER_RESET            0x1000u

#define EMBER_NETWORK_PARAMETERS_LEN            20u /* epid8+pan2+tx+ch+join+mgr2+upd+channels4 */

#define EZSP_CONFIG_PACKET_BUFFER_COUNT   0x01u
#define EZSP_CONFIG_NEIGHBOR_TABLE_SIZE   0x02u
#define EZSP_CONFIG_ADDRESS_TABLE_SIZE        0x05u
#define EZSP_CONFIG_MULTICAST_TABLE_SIZE      0x06u
#define EZSP_CONFIG_STACK_PROFILE             0x0Cu /**< 2 = ZigBee 3.0 beacon/profile */
#define EZSP_CONFIG_SECURITY_LEVEL        0x0Du
#define EZSP_CONFIG_INDIRECT_TRANSMISSION_TIMEOUT 0x12u
#define EZSP_CONFIG_TRUST_CENTER_ADDRESS_CACHE_SIZE 0x19u
#define EZSP_CONFIG_KEY_TABLE_SIZE             0x1Eu /**< TC link-key slots for joins */
#define EZSP_CONFIG_APPLICATION_ZDO_FLAGS      0x2Au
#define EZSP_CONFIG_SUPPORTED_NETWORKS         0x2Du

#define EZSP_TRUST_CENTER_POLICY          0x00u
#define EZSP_POLICY_TC_REJOINS_USING_WELL_KNOWN_KEY 0x09u
#define EZSP_DECISION_ALLOW_JOINS         0x01u
#define EZSP_DECISION_ALLOW_UNSECURED_REJOINS 0x02u
#define EZSP_DECISION_SEND_KEY_IN_CLEAR   0x04u
/** Decision for TC_REJOINS_USING_WELL_KNOWN_KEY_POLICY (EzspDecisionId.ALLOW_JOINS). */
#define EZSP_DECISION_ALLOW_TC_REJOINS_USING_WELL_KNOWN_KEY 0x00u
#define EZSP_SEC_MAN_FLAGS_NONE           0x00u

#define EMBER_NO_NETWORK             0u
#define EMBER_JOINING_NETWORK        1u
#define EMBER_JOINED_NETWORK         2u
#define EMBER_JOINED_NETWORK_NO_PARENT 3u

#define EMBER_OUTGOING_DIRECT        0u
#define EMBER_APS_OPTION_RETRY       0x0040u
#define EMBER_APS_OPTION_ENABLE_ROUTE_DISCOVERY 0x0100u

/** EmberDeviceUpdate (trustCenterJoinHandler status). */
#define EMBER_STANDARD_SECURITY_SECURED_REJOIN   0u
#define EMBER_STANDARD_SECURITY_UNSECURED_JOIN   1u
#define EMBER_DEVICE_LEFT                        2u
#define EMBER_STANDARD_SECURITY_UNSECURED_REJOIN 3u

/** EmberJoinDecision (trustCenterJoinHandler policyDecision). */
#define EMBER_USE_PRECONFIGURED_KEY  0u
#define EMBER_SEND_KEY_IN_THE_CLEAR  1u
#define EMBER_DENY_JOIN              2u
#define EMBER_NO_ACTION              3u

/** Build legacy version command (only allowed before negotiation). */
size_t ezsp_build_version_legacy(uint8_t *out, size_t cap, uint8_t seq, uint8_t desired_proto);

/**
 * Build EZSP v8+ command: seq | fc_lo | fc_hi | id_lo | id_hi | params.
 * fc_hi uses frameFormatVersion=1 (0x01).
 */
size_t ezsp_build_cmd(uint8_t *out, size_t cap, uint8_t seq, uint16_t frame_id,
                      const uint8_t *params, size_t params_len);

typedef struct {
    uint8_t seq;
    uint8_t fc_lo;
    uint8_t fc_hi;
    uint16_t frame_id;
    const uint8_t *params;
    size_t params_len;
    bool is_response;
    bool callback_pending;
    bool is_async_callback;
    bool extended; /**< true if 2-byte FC+ID */
} ezsp_view_t;

/**
 * Parse EZSP payload (ASH DATA field after de-randomize).
 * @param extended  true after successful version (≥8): 2-byte FC + Frame ID.
 */
bool ezsp_parse(const uint8_t *data, size_t len, bool extended, ezsp_view_t *out);

#ifdef __cplusplus
}
#endif
