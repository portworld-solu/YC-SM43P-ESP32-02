# Branch: `product/zb-gw`

This working tree is the **Zigbee gateway** firmware for the **YC-S3-02** board (panel Hub UI + ZYZBP008 Host).

| Item | Value |
|------|--------|
| Repo | https://github.com/portworld-solu/SM-43P-ESP32-S3-02 |
| This branch | `product/zb-gw` |
| Hub SDK (RS485 default) | `main` |
| EFC / GIF demo | `product/efc` |

```powershell
git clone -b product/zb-gw --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-zb-gw
```

UART0 is claimed for Zigbee (ASH/EZSP, fallback `0xFE`). Do **not** merge this branch into `main`. Board-level pin fixes: cherry-pick BSP only.

Product docs in this tree: `docs/PRODUCT_ZB_GW_OVERVIEW.md`, `docs/ZIGBEE_GUIDE.md`.  
Branch map (on `main`): `docs/BRANCHES.md`. Git recipes (on `main`): `docs/GIT_WORKFLOWS.md`.
