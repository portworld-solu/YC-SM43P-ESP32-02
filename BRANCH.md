# Branch: `product/zb-gw`

This working tree is the **Zigbee gateway** firmware for the **YC-S3-02** board (panel Hub UI + ZYZBP008 Host).

| Item | Value |
|------|--------|
| Repo | https://github.com/portworld-solu/YC-SM43P-ESP32-02 |
| This branch | `product/zb-gw` |
| Hub SDK (RS485 default) | `main` |
| EFC / GIF demo | `product/efc` |

```powershell
git clone -b product/zb-gw --single-branch https://github.com/portworld-solu/YC-SM43P-ESP32-02.git SM43P-02-zb-gw
```

UART0 is claimed for Zigbee (ASH/EZSP, fallback `0xFE`). Do **not** merge this branch into `main`. Board-level pin fixes: cherry-pick BSP only.

Product docs in this tree: `docs/PRODUCT_ZB_GW_OVERVIEW.md`, `docs/ZIGBEE_GUIDE.md`, `docs/SYSTEM_CONFIG_TABLE.md`.  
Branch map (on Hub `main`): `docs/BRANCHES.md`.

## Stay a branch — or become its own `main`?

This tree is a **shippable Zigbee gateway**, not a Hub SDK feature. UART0 is exclusive; do **not** merge into `main`.

| Option | Verdict |
|--------|---------|
| Keep **`product/zb-gw`** on this repo | **Do this now.** Same YC-S3-02 board / BSP / Hub UI. Clone with `-b product/zb-gw`. |
| Replace this repo’s **`main`** with the gateway | **No.** GitHub default clone must stay the RS485 Hub SDK. |
| New repo whose **`main` is the gateway** | **Later**, if customers clone this SKU as a standalone product (same split as first-gen HA: Hub SDK vs `…-homeassistant`). Suggested name `YC-SM43P-ESP32-02-zb-gw`. |

`product/efc` stays a branch of the Hub SDK (demo, not a SKU).
