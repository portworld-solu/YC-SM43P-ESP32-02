# 1、Flash程序烧录方式(直接烧录)

> 状态：有道已有正文 · 本文件作仓库校对骨架  
> 填地址时对照实际 `partition-table` / CSV，勿抄错。

---

## 一、准备文件

1、`bootloader.bin`  引导文件  
2、`partition-table.bin`  文件分区表  
3、`ota_data_initial.bin`  OTA数据初始化表  
4、`lvgl_demo_v8.bin`  主程序表（TODO：若客户包固件名不同，改成实际文件名）  
5、`storage.bin`  spiffs文件表（**必须烧录，否则图标空白**）  

（可选）地址速查表 — 填入后删除 TODO：

| 文件 | 烧录地址 | 备注 |
|------|----------|------|
| bootloader.bin | TODO：如 `0x0` | |
| partition-table.bin | TODO：如 `0x8000` | |
| ota_data_initial.bin | TODO | |
| 主程序 .bin | TODO：如 `0x10000` | |
| storage.bin | TODO | SPIFFS |

---

## 二、打开flash烧录工具

1、点击 ChipType 选择 `ESP32-S3`  
[截图]

2、点击，进入到烧录页  
[截图]

---

## 三、详细操作

1、选中要烧录的文件  
[截图]

2、填入烧录的文件地址并启用文件  
[截图]

3、选择烧录参数  
[截图]  
   1、勾选 SPI 速度(默认)  
   2、勾选 DIO 模式(默认)  
   3、勾选 DoNotChgBin(默认)  
   4、通过 Type-C 连接开发板，并选择设备 COM 端口号  
   5、选择烧录的波特率  

4、点击擦除程序，并显示擦除成功  
[截图]

5、点击开始烧录，并显示烧录中  
[截图]

6、烧录成功  
[截图]

7、点击 reset 复位按钮，显示最终成果  
[截图]

---

## 四、特殊情况

### 1、烧录失败情况一

- 地址可能填写错误  
[截图]  
- 或者当前文件的 CSV 分区表不一致  
[截图]

### 2、烧录失败情况二

- 串口连接失败  
[截图]  
- 方法1、长按 BOOT 键，点击 start  
- 方法2、长按 BOOT 键，然后再短按 RESET 复位键，然后再松开 BOOT 键，点击 start  

### 3、烧录失败情况三

- 对应参数设置错误  
[截图]  
- 波特率过高也会导致中间烧录失败，可以降低烧录的波特率  
- DoNotChgBin 勾选后，不会修改 bin 文件里的 SPI 配置  

---

## （可选）相关仓库文档

- `docs/api_guide/zh/02_build.md`
- `docs/THEME_SECONDARY_DEV.md`
