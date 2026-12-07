# -*- coding: utf-8 -*-
"""Ensure lvgl_port_disp_wait_rgb_trans_done exists (LVGL9 path preferred).

Idempotent. Re-run after component-manager re-downloads.
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HDR = ROOT / "managed_components" / "espressif__esp_lvgl_port" / "include" / "esp_lvgl_port_disp.h"
SRC9 = (
    ROOT
    / "managed_components"
    / "espressif__esp_lvgl_port"
    / "src"
    / "lvgl9"
    / "esp_lvgl_port_disp.c"
)
SRC8 = (
    ROOT
    / "managed_components"
    / "espressif__esp_lvgl_port"
    / "src"
    / "lvgl8"
    / "esp_lvgl_port_disp.c"
)

DECL = """
/**
 * @brief Wait until RGB/DPI frame transfer completes (vsync / frame_buf_complete)
 */
esp_err_t lvgl_port_disp_wait_rgb_trans_done(lv_display_t *disp, uint32_t ticks_to_wait);
"""

IMPL9 = r"""
esp_err_t lvgl_port_disp_wait_rgb_trans_done(lv_display_t *disp, uint32_t ticks_to_wait)
{
    if (disp == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lvgl_port_display_ctx_t *disp_ctx = (lvgl_port_display_ctx_t *)lv_display_get_driver_data(disp);
    if (disp_ctx == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (disp_ctx->trans_sem == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    (void)xSemaphoreTake(disp_ctx->trans_sem, 0);
    if (xSemaphoreTake(disp_ctx->trans_sem, ticks_to_wait) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}
"""

IMPL8 = r"""
esp_err_t lvgl_port_disp_wait_rgb_trans_done(lv_disp_t *disp, uint32_t ticks_to_wait)
{
    if (disp == NULL || disp->driver == NULL || disp->driver->user_data == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    lvgl_port_display_ctx_t *disp_ctx = (lvgl_port_display_ctx_t *)disp->driver->user_data;
    if (disp_ctx->trans_sem == NULL) {
        return ESP_ERR_NOT_SUPPORTED;
    }
    (void)xSemaphoreTake(disp_ctx->trans_sem, 0);
    if (xSemaphoreTake(disp_ctx->trans_sem, ticks_to_wait) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}
"""


def patch_header() -> str:
    if not HDR.is_file():
        return f"skip: {HDR} missing"
    text = HDR.read_text(encoding="utf-8")
    if "lvgl_port_disp_wait_rgb_trans_done" in text:
        return "ok: header already patched"
    needle = "esp_err_t lvgl_port_remove_disp(lv_display_t *disp);"
    if needle not in text:
        return "skip: unexpected header"
    HDR.write_text(text.replace(needle, needle + "\n" + DECL, 1), encoding="utf-8")
    return "patched: header"


def patch_src(path: Path, impl: str, flush_ready_needle: str) -> str:
    if not path.is_file():
        return f"skip: {path.name} missing"
    text = path.read_text(encoding="utf-8")
    if "lvgl_port_disp_wait_rgb_trans_done" in text:
        return f"ok: {path.parent.name} already patched"
    if flush_ready_needle not in text:
        # Append before end of file as fallback
        path.write_text(text.rstrip() + "\n\n" + impl.lstrip("\n"), encoding="utf-8")
        return f"patched: {path.parent.name} (append)"
    path.write_text(text.replace(flush_ready_needle, flush_ready_needle + "\n" + impl.lstrip("\n"), 1), encoding="utf-8")
    return f"patched: {path.parent.name}"


def main() -> int:
    print(patch_header())
    print(patch_src(
        SRC9,
        IMPL9,
        "void lvgl_port_flush_ready(lv_display_t *disp)\n{\n    assert(disp);\n    lv_display_flush_ready(disp);\n}\n",
    ))
    print(patch_src(
        SRC8,
        IMPL8,
        "void lvgl_port_flush_ready(lv_disp_t *disp)\n{\n    assert(disp);\n    assert(disp->driver);\n    lv_disp_flush_ready(disp->driver);\n}\n",
    ))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
