# Branch: `product/efc`

This working tree is the **LVGL 9 EFC / GIF demo** for the **YC-S3-02** board.

| Item | Value |
|------|--------|
| Repo | https://github.com/portworld-solu/SM-43P-ESP32-S3-02 |
| This branch | `product/efc` |
| Hub SDK | `main` |
| Zigbee gateway | `product/zb-gw` |

```powershell
git clone -b product/efc --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-efc
```

Do **not** merge this branch into `main` (LVGL 9 vs Hub LVGL 8). Board-level pin fixes: cherry-pick BSP only.

Branch map (on `main`): `docs/BRANCHES.md`. Git recipes (on `main`): `docs/GIT_WORKFLOWS.md`.
