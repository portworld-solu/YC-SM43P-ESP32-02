# YC-S3-02 Zigbee Gateway Hub SDK

**GitHub:** [portworld-solu/SM-43P-ESP32-S3-02](https://github.com/portworld-solu/SM-43P-ESP32-S3-02) · 本树是分支 **`product/zb-gw`**（说明见根目录 [BRANCH.md](./BRANCH.md)）

```powershell
git clone -b product/zb-gw --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-zb-gw
```

独立产品工程：屏中控 + ZYZBP008 Zigbee 协调器（Host 默认 **ASH/EZSP**，可自动回落知易 `0xFE`）。

从中性 SDK（同仓 **`main`**）**分叉**，默认占用 UART0 做网关，**不要**把本分支 merge 进 `main`。EFC 演示在 **`product/efc`**。

| 文档 | 说明 |
|------|------|
| **[docs/PRODUCT_ZB_GW_OVERVIEW.md](docs/PRODUCT_ZB_GW_OVERVIEW.md)** | ★ 与中性差异、改动清单、合回边界 |
| [docs/ZIGBEE_GUIDE.md](docs/ZIGBEE_GUIDE.md) | 入网 SOP / 稳定性红线 |
| [docs/ANALYSIS_OPTIMIZATION.md](docs/ANALYSIS_OPTIMIZATION.md) | 分叉原因与演进记录 |
| [docs/DEV_API.md](docs/DEV_API.md) | 开发 API |
| [AGENTS.md](AGENTS.md) | 维护硬规则 |

---

## 架构

```
LVGL / hub_model（仅已绑定控件）
      │
hub_zb_ui / 房间页          ← 搜索入网 · 分类 · 选房 · 空房隐藏
      │
app_bus_bridge
      │
app_zigbee_map ←── NVS 持久化
      │
app_zigbee_gw + ash/ezsp/FE ← UART0 Host
      │
ZYZBP008 NCP
```

---

## 使用流程（屏上）

1. **设置 → Zigbee 组网**（或首页空态 CTA）  
2. **打开网络 / 搜索入网** → 子设备入网后出现在列表  
3. 点选设备 → 选房间 → 房间页出现控件并可控制  
4. 未分配设备的房间不显示在 Tab / 首页格  

程序化：

```c
(void)app_bus_bridge_permit_join(60);
(void)app_bus_bridge_discover();
(void)app_bus_bridge_bind_device(0x1234, 1, 0); /* 客厅 */
```

---

## 构建 / 整包

```powershell
cd e:\show\lvglframe\customer_sdk_yc_s3_02_zb_gw
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

整片合并固件（bootloader + 分区表 + app + SPIFFS）：

```text
release/yc_s3_02_zb_gw_full_16MB.bin
```

默认主题：`APP_UI_THEME_SLATE`（`main/app_ui_theme_select.h`）。
