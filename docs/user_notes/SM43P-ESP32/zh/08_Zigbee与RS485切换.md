# 8、Zigbee 与 RS485 功能切换

> 状态：可跟做 · UART0 互斥，默认 485

完整电路与 API 说明：[docs/HOWTO_SWITCH_RS485_ZIGBEE.md](../../../HOWTO_SWITCH_RS485_ZIGBEE.md)

---

## 一、准备

1、板型：**YC-S3-02**（本仓 `SM-43P-ESP32-S3-02`），不是第一代 YC-SM43P  
2、已完成第 1、2 篇：固件已烧、屏能点  
3、明确本次只要 **RS485** 还是要 **Zigbee**（两者不能同时占用 UART0）  
4、源码头文件：`board_uart_mux.h`、`board_zigbee.h`  

---

## 二、打开位置

1、硬件：看板上 UART 模拟开关（两颗 GT4157 + Q2）  
![GT4157 mux](../../../images/uart0_gt4157_mux.png)

2、软件默认：`main/main.c` 里启动调用 `board_uart0_claim_rs485()`  
3、切换 API：`components/board_zigbee/include/board_uart_mux.h`

---

## 三、详细操作

### 1、确认当前是哪一路

1、看串口日志：`UART0 route → RS485` 或 `UART0 route → Zigbee`  
2、或在代码里调用 `board_uart0_is_zigbee()`  
3、成功判据：能说出当前是 485 还是 Zigbee  

### 2、要用 RS485 控灯 / 继电器（默认）

1、保持出厂默认，或执行 `board_uart0_claim_rs485()`  
2、按第 7 篇接 485 A/B  
3、成功判据：屏上开关能驱动从站  

### 3、要切到 Zigbee 模组

1、停止正在进行的 485 轮询 / 写寄存器  
2、调用：

```c
board_uart0_claim_zigbee();
```

3、等待日志 `UART0 mux → Zigbee`（固件会打开射频并复位 ZYZBP008）  
4、此后 UART0 只给 Zigbee Host 使用  
5、成功判据：日志已切到 Zigbee；485 从站暂时不再应答屏控  

### 4、用完 Zigbee，切回 RS485

1、调用 `board_uart0_claim_rs485()`  
2、成功判据：日志 `UART0 mux → RS485`；第 7 篇的从站重新可控  

### 5、只测模组是否在位（测完自动回 485）

```c
board_zigbee_probe_result_t zb;
board_zigbee_probe(&zb, false);
```

成功判据：`zb.at_ok` 或查看 `zb.hint`，且路由回到 RS485。

---

## 四、特殊情况

### 1、切到 Zigbee 后灯控失灵

- 现象：485 灯不再跟手  
- 原因：UART0 已给 Zigbee，RS485 被挂起  
- 方法1、调用 `board_uart0_claim_rs485()`  
- 方法2、重启（默认仍是 485）  

### 2、claim_zigbee 失败

- 现象：返回 `ESP_ERR_NOT_SUPPORTED`  
- 原因：未开 `CONFIG_APP_ENABLE_ZIGBEE`，或 NCA9555 未初始化  
- 方法1、确认 `sdkconfig.board.yc_s3_02.defaults` 中该项为 `y`  
- 方法2、等显示 / 扩展器 init 完成后再切  

### 3、需要开机就走 Zigbee

- 现象：每次上电都是 485  
- 原因：`main.c` 默认 `claim_rs485`  
- 方法1、把该调用改成 `board_uart0_claim_zigbee()` 后重烧  
- 方法2、网关类产品用独立工程，不要在本中性 SDK 里硬堆完整网关 UI  

---

## （可选）相关仓库文档

- `docs/HOWTO_SWITCH_RS485_ZIGBEE.md`
- `docs/BOARD_PINOUT.md`（UART0 mux 表）
- `docs/images/uart0_gt4157_mux.png`
