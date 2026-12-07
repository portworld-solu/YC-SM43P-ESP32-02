# -*- coding: utf-8 -*-
"""Soft-fail LVGL9 esp_lvgl_port touch I2C errors (no ESP_ERROR_CHECK abort).

Idempotent. Re-run after component-manager re-downloads.
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SRC = (
    ROOT
    / "managed_components"
    / "espressif__esp_lvgl_port"
    / "src"
    / "lvgl9"
    / "esp_lvgl_port_touch.c"
)

OLD = """    /* Read data from touch controller into memory */
    ESP_ERROR_CHECK(esp_lcd_touch_read_data(touch_ctx->handle));

    /* Read data from touch controller */
    ESP_ERROR_CHECK(esp_lcd_touch_get_data(touch_ctx->handle, touch_data, &touch_cnt, CONFIG_ESP_LCD_TOUCH_MAX_POINTS));
"""

NEW = """    /* Soft-fail: transient I2C NACK/busy must not abort (matches LVGL8 port behavior). */
    if (esp_lcd_touch_read_data(touch_ctx->handle) != ESP_OK) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
    if (esp_lcd_touch_get_data(touch_ctx->handle, touch_data, &touch_cnt, CONFIG_ESP_LCD_TOUCH_MAX_POINTS) != ESP_OK) {
        data->state = LV_INDEV_STATE_RELEASED;
        return;
    }
"""


def main() -> int:
    if not SRC.is_file():
        print(f"skip: {SRC} missing")
        return 0
    text = SRC.read_text(encoding="utf-8")
    if "Soft-fail: transient I2C" in text:
        print(f"ok: already patched {SRC.name}")
        return 0
    if OLD not in text:
        print(f"warn: expected ESP_ERROR_CHECK block not found in {SRC.name}")
        return 0
    SRC.write_text(text.replace(OLD, NEW, 1), encoding="utf-8")
    print(f"patched: {SRC}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
