# YC-S3-02 中性软件：分析与优化

本文说明为何新建 `customer_sdk_yc_s3_02`、相对 `customer_sdk` / `esp32_s3_frame` 的取舍，以及已落地的优化点。

---

## 1. 为什么新建工程而不是改 `customer_sdk`

| 维度 | 结论 |
|------|------|
| 硬件分叉 | 旧 SM43P：CH390 CS@P0.5、INT@GPIO6；新板 **CS/INT 对调**，扩展器 P1 新增 Zigbee/ALS 脚。同一默认配置无法同时服务两板。 |
| 交付物 | `customer_sdk` 继续服务旧板 / 公开仓；本树专供 YC-S3-02 OEM 中性交付。 |
| 风险 | 原地改会破坏已出货旧板文档与引脚预设。 |

参考实现来自 `esp32_s3_frame`（测试台 + `frame_*` 模块），但中性软件保留 **Hub 主题 / hub_model / 开放二次开发层**，不引入整套 `frame_init` / testbench。

---

## 2. 架构取舍（相对 esp32_s3_frame）

| 项 | esp32_s3_frame | 本中性 SDK | 原因 |
|----|----------------|------------|------|
| 启动 | `FRAME_MODULE_DEFINE` + WHOLE_ARCHIVE | 显式 `main.c` bring-up | 客户可读、易裁剪 |
| UI | 硬件测试台为主 | Hub 十套主题 | 中性产品形态 |
| 命名 | `frame_als` / `frame_uart_mux` | `board_als` / `board_uart_mux` | 与 `board_bsp` / `app_*` 一致 |
| 红外 | ALS 芯片 IR/PS 自检 | 同左（非独立 IR 遥控收发） | 硬件是 Light FPC，不是 NEC 遥控器 |

---

## 3. 关键资源冲突（必须遵守）

```text
UART0 (GPIO43/44)
  └─ GT4157 ← GPIO_SW(P1.2)
        ├─ NO  → RS485 / FPC20     ← 默认，产品 Modbus
        └─ NC  → Zigbee ZYZBP008   ← claim 时上电 + RST

TP I2C (GPIO15/7)
  └─ GT911 + NCA9555 + AHT20 + ALS(+IR PS)
        └─ 同时访问会打触摸 → exclusive + aht20_pause
```

**产品策略建议**

1. **默认 RS485**：开机 `board_uart0_claim_rs485()`，Zigbee RF 关闭。  
2. **短时 Zigbee**：`board_zigbee_probe(..., false)` 或 `claim_zigbee` → 业务 → `claim_rs485`。  
3. **长期 Zigbee 网关**：不要在本中性树里改产品路径；请用独立工程  
   [`../customer_sdk_yc_s3_02_zb_gw/`](../customer_sdk_yc_s3_02_zb_gw/)（永久 claim Zigbee + 命令适配层）。  
4. **ALS**：后台 probe 软失败；读 lux 时独占总线，避免与 GT911/AHT20 争用。

---

## 4. 已落地优化

| 优化 | 做法 |
|------|------|
| CH390 稳态 | 软 CS@GPIO6 + INT 轮询；SPI **4 MHz**；ETH `route_prio=150` |
| UART 所有权 | `board_uart0_*` 单入口；`app_rs485_set_suspended` 跟路由回调 |
| TP 总线门禁 | GT911 read 包装 + `board_tp_i2c_*`；ALS enter/leave 调 `aht20_pause_i2c` |
| AHT20 协同 | `ui_bg` 优先走同一 TP lock；exclusive 期间跳过轮询 |
| 启动顺序 | 显示 → ETH → claim RS485 → ALS init → RS485 → WiFi/BT |
| 配置可发现 | `sdkconfig.board.yc_s3_02.defaults` + menuconfig ALS/Zigbee |
| 文档分轨 | 本树文档不污染旧 `customer_sdk` |

---

## 5. 后续可选项（未做，按需）

- Hub UI 展示 ALS lux / 接近档（需主题页接入 `board_als_read`）  
- Zigbee 正式网关产品：见 `customer_sdk_yc_s3_02_zb_gw`（本树仅保留 probe）  

- 独立 RTC 驱动 + `pause_i2c`（与 ALS 同总线时更稳）  
- 将 `board_als` 芯片驱动再拆成可选 Kconfig，减小 flash  

---

## 6. 验证清单（板级）

1. 显示 / 触摸 / 背光 / 蜂鸣  
2. ETH：网线 → IP（VID 失败查 CS=GPIO6）  
3. RS485 Modbus 点表  
4. `board_zigbee_probe` → AT OK → 自动回 RS485  
5. `board_als_scan_bus` / `board_als_read` → lux；有 PS 芯片时测接近 / IR blink  
6. WiFi + BLE 与 ETH 共存（低堆时 ETH 可暂停）
