# -*- coding: utf-8 -*-
"""LVGL9 demo: ensure ESP-EFC LVGL widget knobs stay enabled.

Filename kept for CMakeLists compatibility (historically an LVGL8 decoder-only patch).
"""
from __future__ import annotations

from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULTS = ROOT / "sdkconfig.defaults"
MARKER = "# EFC_LVGL9_DEMO"


def ensure_defaults() -> str:
    block = "\n".join(
        [
            "",
            MARKER,
            "CONFIG_ESP_EFC_LVGL_WIDGET=y",
            "CONFIG_ESP_EFC_DECODE_4X4_ONLY=y",
            "CONFIG_ESP_EFC_USE_SIMD=y",
            "",
        ]
    )
    text = DEFAULTS.read_text(encoding="utf-8") if DEFAULTS.is_file() else ""
    if MARKER in text:
        return "ok: sdkconfig.defaults already has EFC LVGL9 knobs"
    # Drop old LVGL8 "widget off" lines if present
    lines = [ln for ln in text.splitlines() if "ESP_EFC_LVGL_WIDGET" not in ln and "EFC_LVGL8_DEMO" not in ln]
    DEFAULTS.write_text("\n".join(lines).rstrip() + "\n" + block, encoding="utf-8")
    return "patched: sdkconfig.defaults for LVGL9 lv_efc"


def main() -> int:
    print(ensure_defaults())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
