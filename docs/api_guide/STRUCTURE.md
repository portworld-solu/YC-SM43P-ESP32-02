# 本手册怎么用

`api_guide` 是二次开发主线。硬件、分支、开箱步骤不在这里展开，用仓库其它客户文档。

## 阅读顺序

1. [仓库文档总入口](../README.md)  
2. [00 二次开发怎么开始](zh/00_secondary_dev.md)  
3. 按目标：[G00 方向](zh/guides/G00_directions.md) 或 [G01 Modbus](zh/guides/G01_modbus_rs485_lvgl.md)  
4. 本板特有： [21 ALS / Zigbee / RTC](zh/21_als_zigbee_rtc.md) · [HOWTO UART0](../HOWTO_SWITCH_RS485_ZIGBEE.md)  
5. 查函数：[DEV_API.md](../DEV_API.md) · [头文件索引](zh/A_headers.md)

## 目录角色

| 路径 | 角色 |
|------|------|
| `zh/00_secondary_dev.md` | 心智模型、三种改法、学习路径 |
| `zh/guides/G00–G07` | 产品形态 / 实战 |
| `zh/01`–`20` | 技术分章 |
| `zh/21_als_zigbee_rtc.md` | **本板** ALS、UART0 mux、RTC |
| `en/` | 英文对应章（G07 清单以中文为准） |

点表与桥接：`main/app/app_modbus_map_config.h`、`app_bus_bridge.*`。  
精简桥接参考：`main/app/examples/`（勿与产品桥接同编）。
