# 本仓分支说明（SM-43P-ESP32-S3-02）

同一 GitHub 仓库、同一块 **YC-S3-02** 硬件，用 **分支** 区分产品固件。不要把三套树混在 `main` 一个工作副本里同时改。

**仓库：** https://github.com/portworld-solu/SM-43P-ESP32-S3-02  
日常 git 命令：[GIT_WORKFLOWS.md](./GIT_WORKFLOWS.md)

---

## 1. 分支地图

| 分支 | 本地工作树（日常改代码） | 产品 | 默认 UART0 |
|------|--------------------------|------|------------|
| **`main`** | `E:\show\lvglframe\customer_sdk_yc_s3_02` | 中性 Hub SDK（LVGL 8、十套主题、485 默认） | RS485 |
| **`product/zb-gw`** | `E:\show\lvglframe\customer_sdk_yc_s3_02_zb_gw` | Zigbee 网关（屏中控 + ZYZBP008 Host） | Zigbee |
| **`product/efc`** | `E:\show\lvglframe\customer_sdk_yc_s3_02_efc` | LVGL 9 EFC / GIF 演示（无 Hub UI） | 不跑 Hub |

```text
git clone https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git
cd SM-43P-ESP32-S3-02

git checkout main              # Hub SDK
git checkout product/zb-gw     # Zigbee 网关
git checkout product/efc       # EFC / GIF demo
```

GitHub 网页：仓库首页分支下拉框选 `main` / `product/zb-gw` / `product/efc`。

---

## 2. 各分支是什么（给客户）

### `main` — Hub UI SDK（本页默认看到的）

- ESP-IDF 5.5 / LVGL 8 / Hub 主题 / Wi‑Fi·MQTT / BLE / RS485
- Zigbee **模组在板**，UART0 **默认 485**；切换见 [HOWTO_SWITCH_RS485_ZIGBEE.md](./HOWTO_SWITCH_RS485_ZIGBEE.md)
- **不要**把 `product/*` 的产品默认合回本分支

### `product/zb-gw` — Zigbee 网关固件

- 从 `main` 分叉后替换为网关工程（`customer_sdk_yc_s3_02_zb_gw`）
- 开机占用 UART0 做 ASH/EZSP（可回落知易 `0xFE`）
- 屏上：设置 → Zigbee 组网 → 入网 → 选房
- 文档在该分支：`docs/ZIGBEE_GUIDE.md`、`docs/PRODUCT_ZB_GW_OVERVIEW.md`

### `product/efc` — LVGL9 表情 / GIF 演示

- 从 `main` 分叉后替换为 EFC 工程（`customer_sdk_yc_s3_02_efc`）
- 保留 YC-S3-02 显示 / 触摸 / SPIFFS；**不启动 Hub**
- 触控顶部 EFC / GIF；资源在 `spiffs_image/efc`、`spiffs_image/gif`
- 必须刷 **storage** 分区

---

## 3. 禁止

| 不要做 | 原因 |
|--------|------|
| 在 `product/zb-gw` 改完直接 merge 进 `main` | 网关默认会污染中性 SDK（UART0 长期 Zigbee） |
| 在 `product/efc` merge 进 `main` | LVGL 9 与 Hub LVGL 8 不能混编 |
| 三套本地目录共用一个「脏」工作区不切回 `main` | `customer_sdk_yc_s3_02` 会被网关/EFC 文件盖掉 |
| `git push --force` 到 `main` | 覆盖客户可见历史 |

板级引脚修复若三边都要：先改 `main`，再 **cherry-pick** 或手工同步到两个产品目录，不要整分支 merge。

---

## 4. 克隆某一产品（客户最短路径）

```powershell
# 只要 Hub SDK
git clone -b main --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-sdk

# 只要 Zigbee 网关
git clone -b product/zb-gw --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-zb-gw

# 只要 EFC 演示
git clone -b product/efc --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-efc
```
