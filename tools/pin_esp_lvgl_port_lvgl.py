# -*- coding: utf-8 -*-
"""No-op under LVGL9 demo: main/idf_component.yml already pins lvgl ^9.2.0.

Kept so root CMakeLists execute_process stays valid after the LVGL8→9 switch.
"""
from __future__ import annotations

print("ok: LVGL9 demo — skip LVGL8 pin")
raise SystemExit(0)
