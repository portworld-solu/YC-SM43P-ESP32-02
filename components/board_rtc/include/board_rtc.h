/**
 * @file board_rtc.h
 * @brief HYM8563 实时时钟模块 — 对外公开 API
 *
 * 模块职责：
 * - 在 TP I2C 总线上初始化 HYM8563TS（PCF8563 兼容）
 * - 后台轮询读取时间，缓存最新快照供 UI / 业务层无阻塞读取
 * - 可选：启动时将 RTC 时间同步到 ESP32 系统时钟
 *
 * 目录结构：
 * @code
 * frame_rtc/
 * ├── include/board_rtc.h   ← 本文件，二次开发唯一入口
 * ├── frame_rtc.c           ← 模块实现
 * ├── driver/hym8563.*      ← 芯片驱动（内部，勿直接引用）
 * ├── Kconfig
 * └── CMakeLists.txt
 * @endcode
 *
 * 依赖与配置（menuconfig）：
 * - CONFIG_APP_ENABLE_RTC           启用模块（默认 WithTheWind 板型）
 * - CONFIG_APP_RTC_I2C_ADDR         I2C 7-bit 地址，默认 0x51
 * - CONFIG_APP_RTC_SYNC_SYSTEM_TIME 启动时 settimeofday()
 * - CONFIG_APP_RTC_POLL_MS          后台轮询间隔（ms）
 *
 * 典型用法：
 * @code
 * // 1. 在 board_port_init() 之后调用（app_core 已集成）
 * esp_err_t err = board_rtc_init();
 *
 * // 2. 读取缓存快照（非阻塞，适合 LVGL 定时器）
 * board_rtc_snapshot_t snap;
 * if (board_rtc_get_snapshot(&snap)) {
 *     char clock[16];
 *     board_rtc_format_clock(&snap, clock, sizeof(clock));
 * }
 *
 * // 3. 校时（写入芯片并刷新缓存）
 * struct tm tm = {
 *     .tm_year = 2026 - 1900, .tm_mon = 5, .tm_mday = 29,
 *     .tm_hour = 14, .tm_min = 30, .tm_sec = 0,
 * };
 * board_rtc_set_time(&tm);
 * @endcode
 */
#pragma once

#include "esp_err.h"
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * @brief RTC 时间快照（由后台任务周期性更新）
 *
 * tm 字段遵循 POSIX struct tm 约定（tm_mon 0–11，tm_year = 年份 - 1900）。
 */
typedef struct {
    struct tm tm;       /**< 本地日历时间 */
    bool valid;         /**< true：VL=0 且各字段在合法范围内 */
    bool voltage_low;   /**< true：备份电池电压过低（VL 位），时间不可信 */
    bool int_active;    /**< true：扩展器 RTCIC_INT_L 引脚当前为有效（低电平） */
} board_rtc_snapshot_t;

/**
 * @brief 初始化 HYM8563 并启动后台轮询任务
 *
 * 须在 board_port_init() 完成 I2C 总线初始化之后调用。
 * 初始化失败仅打 ESP_LOGW，不 abort；可通过 board_rtc_is_available() 查询。
 *
 * @return ESP_OK                 成功
 * @return ESP_ERR_INVALID_STATE  I2C 总线未就绪
 * @return ESP_ERR_NOT_FOUND      芯片未应答（probe 失败）
 * @return ESP_ERR_NO_MEM         互斥锁或任务创建失败
 * @return ESP_ERR_NOT_SUPPORTED  CONFIG_APP_ENABLE_RTC 未启用
 */
esp_err_t board_rtc_init(void);

/**
 * @brief 查询 RTC 模块是否已成功初始化
 *
 * @return true  init 成功且芯片在线
 * @return false 未启用、未 init 或 init 失败
 */
bool board_rtc_is_available(void);

/**
 * @brief 暂停/恢复后台 I2C 轮询（与触摸/光感共用 TP I2C 时避免抢总线）
 *
 * pause=true 时任务仍存活，但跳过 hym8563 读。可嵌套计数，成对调用。
 */
void board_rtc_pause_i2c(bool pause);

/**
 * @brief 非阻塞读取最新时间快照
 *
 * 从后台缓存拷贝数据，适合 UI 定时刷新。若锁被占用则立即返回 false。
 *
 * @param[out] out  输出快照；不可为 NULL
 * @return true   out->valid 为 true，时间可信
 * @return false  模块不可用、参数无效、锁忙或时间无效
 */
bool board_rtc_get_snapshot(board_rtc_snapshot_t *out);

/**
 * @brief 将 struct tm 写入 RTC 芯片并刷新内部缓存
 *
 * tm 使用 POSIX 约定。写入成功后立即更新快照，无需等待下一轮轮询。
 *
 * @param[in] tm  待写入时间；不可为 NULL
 * @return ESP_OK                 成功
 * @return ESP_ERR_INVALID_ARG    tm 为 NULL
 * @return ESP_ERR_INVALID_STATE  模块未 init
 * @return ESP_ERR_NOT_SUPPORTED  CONFIG_APP_ENABLE_RTC 未启用
 * @return 其他                   I2C 写入错误
 */
esp_err_t board_rtc_set_time(const struct tm *tm);

/**
 * @brief 将 RTC 当前时间同步到 ESP32 系统时钟（settimeofday）
 *
 * 仅当时间 valid 时生效。启动时若 CONFIG_APP_RTC_SYNC_SYSTEM_TIME=y 会自动调用一次；
 * 业务层可在 NTP 校时后反向写入 RTC，或手动触发此函数。
 *
 * @return ESP_OK                 同步成功
 * @return ESP_ERR_INVALID_STATE  模块未 init 或时间无效
 * @return ESP_ERR_NOT_SUPPORTED  CONFIG_APP_ENABLE_RTC 未启用
 */
esp_err_t board_rtc_sync_system_time(void);

/**
 * @brief 格式化为 "HH:MM:SS"
 *
 * 无效快照输出 "--:--:--"。
 *
 * @param[in]  snap  快照；可为 NULL（输出占位符）
 * @param[out] buf   输出缓冲区
 * @param[in]  len   buf 容量
 */
void board_rtc_format_clock(const board_rtc_snapshot_t *snap, char *buf, size_t len);

/**
 * @brief 格式化为 "YYYY-MM-DD HH:MM:SS"
 *
 * 无效快照输出 "--"。show_flags=true 时在末尾附加 " VL" / " INT" 标记。
 *
 * @param[in]  snap       快照
 * @param[out] buf        输出缓冲区
 * @param[in]  len        buf 容量
 * @param[in]  show_flags true 时在末尾附加 VL / INT 标记
 */
void board_rtc_format_datetime(const board_rtc_snapshot_t *snap, char *buf, size_t len, bool show_flags);

#ifdef __cplusplus
}
#endif
