# Agent notes — YC-S3-02 Zigbee Gateway SDK

Standalone product fork of `../customer_sdk_yc_s3_02/`. Do **not** merge Zigbee-gateway defaults back into the neutral SDK.

Read: [docs/PRODUCT_ZB_GW_OVERVIEW.md](docs/PRODUCT_ZB_GW_OVERVIEW.md) (vs 中性差异), [docs/ZIGBEE_GUIDE.md](docs/ZIGBEE_GUIDE.md), [docs/ANALYSIS_OPTIMIZATION.md](docs/ANALYSIS_OPTIMIZATION.md), [docs/DEV_API.md](docs/DEV_API.md).

**Rules:**

- No blocking Zigbee UART I/O inside LVGL callbacks (`app_bus_bridge_*` / timers only).
- UART0 is Zigbee-only (`CONFIG_APP_ENABLE_ZIGBEE_GW=y`).
- Host protocol is **auto-detected**: board NCP speaks **ASH/EZSP** after reset (`app_zigbee_ash.*`); Zhiyi `0xFE` (`app_zigbee_gw_proto.h` / `app_zigbee_gw_frame.*`) if that firmware is present. Do not assume FE-only.
- Room UI shows only rooms with bound devices; widgets come from `app_zigbee_map_rebuild_model`.
- Join close is **one-shot** (`s_join_close_done`); never loop `Mgmt_Permit_Joining(0)` — it storms the air and causes ZCL timeouts.
- Join window: do not rewind ASH `frm_tx` on stale ACKs; soft-resync only after repeated timeouts, and always re-apply config/endpoint + `networkInit` before declaring the net lost.
- On spurious `NETWORK_CLOSED` while the host window is open → re-permit for remaining time.
- Host device table is NVS-backed (`zb_gw/devs`); do not leave/reform a live net just because RAM table is empty.
- Coex during join: pause Wi-Fi scan only — do not `esp_wifi_stop`.
- Multi-EP devices: one card / one room widget (`endpoint=0`) with per-gang controls; RGB lights use `HUB_W_RGB` (on + level + color).
- Sensors: `HUB_W_CONTACT` / `HUB_W_MOTION` / `HUB_W_ENV` are report-only (`APP_ZB_ENC_SENSOR`); parse IAS Zone / Temp 0x0402 / RH 0x0405 / Occupancy 0x0406 — do not poll OnOff for them.
