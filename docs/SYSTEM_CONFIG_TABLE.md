# 系统信息与配置表（Zigbee 网关）

屏上：**设置 → 系统信息**（列表最后一项）— 产品 / 设备固件 / **已编入**功能 On·Off / **Zigbee Host 快照** /（仅 HA 编入时）HA 连接。

**开发者编辑入口：** [`main/app/app_system_profile.h`](../main/app/app_system_profile.h)

本页文案属于 **YC-S3-02 + `product/zb-gw`**，不要抄第一代 Hub（395HSD / RS485 默认）或中性 `main` 的品名。

| `.h` 分区 | 屏上？ | 用途 |
|-----------|--------|------|
| `APP_SYS_PRODUCT_*` | 是 | 品名 YC-S3-02 Zigbee Gateway / SKU SM43P-02-ZBGW / 板型 / UART0 备注 |
| `APP_SYS_FEATURE_TABLE` | 条件 | `supported=0` 不显示；HA/Bemfa 还要求对应 `APP_FEATURE_*` |
| `APP_SYS_CONFIG_TABLE` | **否** | 改 Zigbee map / UART0 mux / YC-S3-02 脚，避免与组网页重复刷屏 |

### 本产品相对 Hub SDK 的差异（屏上能看到的）

| 项 | 本工程 `product/zb-gw` | 中性 `main` / 第一代 Hub |
|----|------------------------|--------------------------|
| 产品名 | Zigbee Gateway | Hub 中控（RS485 演示） |
| UART0 | **永久 Zigbee**（ZYZBP008 · ASH/EZSP） | 默认 RS485 / Modbus |
| 功能表主项 | Zigbee GW、ALS/IR、CH390 CS=GPIO6 | Bemfa/HA、RS485 点表 |
| 运行快照 | Host 就绪 / 设备数 / 开窗 / map 绑定 | （第一代）HA URI |
| RS485 | `supported=0`，不上屏 | 作为主总线展示 |

### HA 代码结论（本分支）

| 项 | 事实 |
|----|------|
| 是否有 HA 源码 | **有**：与 Hub SDK 同源 `cloud_wifi` |
| 开关 | `CONFIG_APP_FEATURE_HA_MQTT`（`app_features.h` → `APP_FEATURE_HA_MQTT`） |
| 系统页规则 | **未编入则不显示**「HA MQTT」行与「HA 连接」分区；本树仅有启停/偏好，无 URI 快照 |

关 HA：`idf.py menuconfig` 清 `APP_FEATURE_HA_MQTT`，或 defaults 写 `# CONFIG_APP_FEATURE_HA_MQTT is not set` 后重配。
