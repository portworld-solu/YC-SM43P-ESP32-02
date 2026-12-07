#pragma once

#include "driver/i2c_master.h"
#include "esp_err.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define STK3311_I2C_ADDR 0x48

esp_err_t stk3311_init(i2c_master_bus_handle_t bus, uint8_t addr_7bit);
/** 始终返回寄存器原始读数（不因 fold 清零）；lux 由 ALS 原始值换算。 */
esp_err_t stk3311_read(float *lux, uint16_t *als, uint16_t *ir, uint16_t *ps);
uint8_t stk3311_pdtid(void);
bool stk3311_has_adc(void);
bool stk3311_led_ok(void);
bool stk3311_map_folded(void);
/** IR 开/关各拍一次全图寄存器，找随光照变化的真实数据窗。 */
esp_err_t stk3311_hunt_live_regs(void);
esp_err_t stk3311_proximity_arm(bool enable);
esp_err_t stk3311_ir_blink(int pulses);
esp_err_t stk3311_ir_flash_visible(uint32_t duration_ms);
void stk3311_deinit(void);

#ifdef __cplusplus
}
#endif
