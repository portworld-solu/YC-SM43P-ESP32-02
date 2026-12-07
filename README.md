# YC-S3-02 · LVGL9 · ESP-EFC + GIF Demo

**GitHub:** [portworld-solu/SM-43P-ESP32-S3-02](https://github.com/portworld-solu/SM-43P-ESP32-S3-02) · 本树是分支 **`product/efc`**（说明见根目录 [BRANCH.md](./BRANCH.md)）

```powershell
git clone -b product/efc --single-branch https://github.com/portworld-solu/SM-43P-ESP32-S3-02.git SM43P-02-efc
```

Hub SDK 在 **`main`**；Zigbee 网关在 **`product/zb-gw`**。不要把本分支 merge 进 `main`（LVGL 9 与 Hub LVGL 8 不能混编）。

基于板级 BSP，全面使用 **LVGL 9**，演示：

| 模式 | 技术 | 资源 |
|------|------|------|
| **EFC** | [`esp_efc_codec`](https://components.espressif.com/components/espressif/esp_efc_codec) `lv_efc` | `/spiffs/efc/*.efc` |
| **GIF** | LVGL9 `lv_gif` | `/spiffs/gif/*.gif` |

触控顶部 **EFC / GIF** 切换；底部 **Prev / Pause / Next**。

---

## 构建

ESP-IDF **5.5.x**，目标 **esp32s3**。

```powershell
cd e:\show\lvglframe\customer_sdk_yc_s3_02_efc
# 首次或依赖变更后：
Remove-Item -Recurse -Force managed_components,dependencies.lock,build,sdkconfig -ErrorAction SilentlyContinue
idf.py set-target esp32s3
idf.py build
idf.py -p COMx flash monitor
```

必须刷入 **storage（SPIFFS）**。

### 资源

```powershell
pip install numpy pillow
python tools\convert_emotes_to_efc.py          # → spiffs_image/efc/*.efc
python tools\prepare_gif_assets.py --max-side 200   # → spiffs_image/gif/*.gif
```

---

## 相对 Hub SDK

保留 YC-S3-02 `board_bsp` / 触摸 / SPIFFS；**不启动 Hub UI**。板级已按 `LVGL_VERSION_MAJOR >= 9` 分支适配 flush / touch / present。
