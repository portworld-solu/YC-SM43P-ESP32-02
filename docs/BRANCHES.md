# 本仓分支说明（YC-SM43P-ESP32-02）

同一 GitHub 仓库、同一块 **YC-S3-02** 硬件，用 **分支** 区分产品固件。网页默认是 **`main`**。

**仓库：** https://github.com/portworld-solu/YC-SM43P-ESP32-02

| 分支 | 产品 | 默认 UART0 |
|------|------|------------|
| **`main`** | 中性 Hub SDK（LVGL 8、十套主题） | RS485 |
| **`product/zb-gw`** | Zigbee 网关（屏中控 + ZYZBP008 Host） | Zigbee |
| **`product/efc`** | LVGL 9 EFC / GIF 演示（无 Hub UI） | 不跑 Hub |

```powershell
git clone -b main --single-branch https://github.com/portworld-solu/YC-SM43P-ESP32-02.git SM43P-02-sdk
git clone -b product/zb-gw --single-branch https://github.com/portworld-solu/YC-SM43P-ESP32-02.git SM43P-02-zb-gw
git clone -b product/efc --single-branch https://github.com/portworld-solu/YC-SM43P-ESP32-02.git SM43P-02-efc
```

已克隆整仓时：`git checkout main` / `git checkout product/zb-gw` / `git checkout product/efc`。

---

## `main` — Hub UI SDK

ESP-IDF 5.5 / LVGL 8 / Hub 主题 / Wi‑Fi·MQTT / BLE / RS485。板上有 Zigbee 模组，UART0 **默认 485**。切换见 [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md)。

不要把 `product/*` 的产品默认 merge 进本分支。

## `product/zb-gw` — Zigbee 网关

开机占用 UART0 做 ASH/EZSP（可回落知易 `0xFE`）。屏上：设置 → Zigbee 组网 → 入网 → 选房。该分支文档：`docs/ZIGBEE_GUIDE.md`、`docs/PRODUCT_ZB_GW_OVERVIEW.md`。

**仓库策略：** 网关继续留在本仓 **`product/zb-gw`**，**不要**把它改成这个仓的 `main`（默认克隆必须仍是 RS485 Hub SDK）。也不要 merge 进 `main`。若网关作为独立 SKU 对外克隆，再另开仓（建议名 `YC-SM43P-ESP32-02-zb-gw`，仓内 `main` = 网关），做法对齐第一代 Hub SDK vs HA 面板分仓。

## `product/efc` — LVGL9 表情 / GIF

保留显示 / 触摸 / SPIFFS，**不启动 Hub**。触控顶部 EFC / GIF；资源在 `spiffs_image/efc`、`spiffs_image/gif`。必须刷 **storage** 分区。

板级引脚若三套固件都要改：分别改各分支，不要整分支 merge（网关会占死 UART0；EFC 是 LVGL 9）。
