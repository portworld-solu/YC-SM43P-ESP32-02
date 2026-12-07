/**
 * @file app_zigbee_gw_proto.h
 * @brief Zhiyi ZYZBP008 coordinator UART protocol constants.
 *
 * Host ↔ module uses binary frames (not AT, not raw EZSP/ASH).
 * Manual: Zigbee 3.0 协调器串口协议文档 v1.11
 *
 * Frame: FE | LEN | CMD0 | CMD1 | ADDR_MODE | ADDR_L | ADDR_H | EP | SEQ | DATA... | XOR
 * LEN = total frame length including FE and XOR (0x09..0x64).
 * Little-endian multi-byte fields. Local ACK: CMD1|0x40; remote report: CMD1|0x80.
 *
 * Dual ACK (tool / manual): many NWK/LIGHT ops first emit LOCAL then REMOTE with same SEQ.
 * - GET_EPS 02/03 → 02/43 then 02/83 (endpoint list only in REMOTE; NWK ≠ 0x0000)
 * - GET_SIMPLE 02/04 → 02/44 then 02/84
 * - NWK_TO_IEEE 02/06 → 02/46 then 02/86 (DATA: req_type, start_index)
 * - LIGHT_ONOFF 05/01 → 05/41 then often 05/81 (+ 05/8A report)
 * Control may wait LOCAL; discovery/attr reads must wait REMOTE.
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define APP_ZB_FRAME_HDR       0xFEu
#define APP_ZB_FRAME_MIN_LEN   0x09u
#define APP_ZB_FRAME_MAX_LEN   0x64u
#define APP_ZB_FRAME_HDR_SIZE  9u  /* FE..SEQ inclusive */
#define APP_ZB_ADDR_MODE_NWK   0x02u
#define APP_ZB_ADDR_MODE_IEEE  0x03u
#define APP_ZB_EP_GREEN_POWER  242u

/** CMD1 flags on responses / reports. */
#define APP_ZB_CMD1_LOCAL_ACK  0x40u
#define APP_ZB_CMD1_REMOTE     0x80u
#define APP_ZB_CMD1_BASE_MASK  0x3Fu

/** Layer CMD0. */
#define APP_ZB_CMD0_SYS   0x01u
#define APP_ZB_CMD0_NWK   0x02u
#define APP_ZB_CMD0_ZCL   0x03u
#define APP_ZB_CMD0_LIGHT 0x05u

/** System CMD1. */
#define APP_ZB_SYS_NET_UP   0x00u /* unsolicited net formed: CMD1|0x80 */
#define APP_ZB_SYS_VER      0x01u

/** Network CMD1. */
#define APP_ZB_NWK_PERMIT_JOIN  0x01u
#define APP_ZB_NWK_JOIN_INFO    0x02u /* unsolicited CMD1|0x80 → 0x82 */
#define APP_ZB_NWK_GET_EPS      0x03u
#define APP_ZB_NWK_GET_SIMPLE   0x04u
#define APP_ZB_NWK_NWK_TO_IEEE  0x06u

/** Light CMD1. */
#define APP_ZB_LIGHT_ONOFF       0x01u
#define APP_ZB_LIGHT_LEVEL       0x02u
#define APP_ZB_LIGHT_GET_ONOFF   0x05u
#define APP_ZB_LIGHT_GET_LEVEL   0x06u
#define APP_ZB_LIGHT_ONOFF_CMD   0x09u /* remote report 0x89 */
#define APP_ZB_LIGHT_ONOFF_REP   0x0Au /* remote report 0x8A */

/** OnOff op / Level op. */
#define APP_ZB_ONOFF_OFF    0x00u
#define APP_ZB_ONOFF_ON     0x01u
#define APP_ZB_ONOFF_TOGGLE 0x02u
#define APP_ZB_LEVEL_MOVE2          0x00u
#define APP_ZB_LEVEL_MOVE2_ONOFF    0x04u
#define APP_ZB_LEVEL_TRANSITION_LE  0x0004u /* 400ms */

/** Node type from join notify. */
#define APP_ZB_NODE_ROUTER   0x01u
#define APP_ZB_NODE_END      0x02u
#define APP_ZB_NODE_SLEEPY   0x03u

#ifdef __cplusplus
}
#endif
