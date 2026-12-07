#!/usr/bin/env python3
"""Strip indoor climate / T-RH UI from Hub theme homes across YC / HA / ZB trees."""
from __future__ import annotations

import re
from pathlib import Path

ROOTS = [
    Path(r"e:/show/lvglframe/customer_sdk_yc_s3_02"),
    Path(r"e:/show/lvglframe/customer_ha_panel"),
    Path(r"e:/show/lvglframe/customer_sdk_yc_s3_02_zb_gw"),
]


def drop_include(text: str) -> str:
    text = re.sub(r'#include\s+"hub_climate_offset\.h"\s*\n', "", text)
    return text


def patch_slate(text: str) -> str:
    text = drop_include(text)
    text = re.sub(
        r"\n    /\* Full-width climate.*?\n    lv_obj_t \*rv = lv_label_create\(clim\);\n"
        r"    lv_label_set_text\(rv, rbuf\);\n"
        r"    hub_style_label\(rv, clim_ok \? p->t1 : p->t3, hub_font_clock\(\)\);\n"
        r"    lv_obj_align\(rv, LV_ALIGN_BOTTOM_RIGHT, -14, -14\);\n",
        "\n",
        text,
        count=1,
        flags=re.S,
    )
    # zb_gw variant uses tnum/rnum differently — broader block
    text = re.sub(
        r"\n    /\* Full-width climate.*?(?=\n    lv_obj_t \*grid = )",
        "\n",
        text,
        count=1,
        flags=re.S,
    )
    text = re.sub(
        r"\n    const bool clim_ok = hub_climate_ui_available\(\);.*?lv_obj_align\(rv, LV_ALIGN_BOTTOM_RIGHT, -14, -14\);\n",
        "\n",
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_ocean(text: str) -> str:
    text = drop_include(text)
    # Replace climate hero with energy shortcut card
    repl = """
    /* Hero → energy (no onboard T/RH hardware) */
    lv_obj_t *hero = lv_btn_create(root);
    lv_obj_remove_style_all(hero);
    hub_apply_card(hero, false);
    theme_card_chrome(hero, false);
    lv_obj_set_width(hero, LV_PCT(100));
    lv_obj_set_height(hero, 88);
    lv_obj_add_event_cb(hero, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_ENERGY);
    {
        lv_obj_t *l2 = lv_label_create(hero);
        lv_label_set_text(l2, hub_tr("今日能耗 · 点此查看", "Today energy · tap"));
        hub_style_label(l2, p->t3, hub_font());
        lv_obj_align(l2, LV_ALIGN_TOP_LEFT, 12, 10);
        char kw[24];
        snprintf(kw, sizeof(kw), "%.2f kW", (double)m->power_kw);
        lv_obj_t *v1 = lv_label_create(hero);
        lv_label_set_text(v1, kw);
        hub_style_label(v1, p->accent, hub_font_clock());
        lv_obj_align(v1, LV_ALIGN_BOTTOM_LEFT, 12, -12);
        lv_obj_t *v2 = lv_label_create(hero);
        lv_label_set_text(v2, hub_model_scene_label(m->active_scene));
        hub_style_label(v2, p->t1, hub_font());
        lv_obj_align(v2, LV_ALIGN_BOTTOM_RIGHT, -12, -12);
    }
"""
    text = re.sub(
        r"\n    /\* Full-width climate.*?\n    \}\n",
        repl,
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_sand(text: str) -> str:
    text = drop_include(text)
    repl = """
    {
        char line[72];
        snprintf(line, sizeof(line), hub_tr("情景 · %s", "Scene · %s"),
                 hub_model_scene_label(m->active_scene));
        lv_obj_t *sc_btn = lv_btn_create(left);
        lv_obj_remove_style_all(sc_btn);
        lv_obj_set_width(sc_btn, LV_PCT(100));
        lv_obj_set_height(sc_btn, LV_SIZE_CONTENT);
        lv_obj_add_event_cb(sc_btn, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_SCENES);
        lbl(sc_btn, line, p->t1, hub_font());
    }
"""
    text = re.sub(
        r"\n    \{\n        const bool clim_ok = hub_climate_ui_available\(\);.*?lbl\(clim_btn, clim, clim_ok \? p->t1 : p->t3, hub_font\(\)\);\n    \}\n",
        repl,
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_bloom_dusk(text: str) -> str:
    text = drop_include(text)
    repl = """
    {
        char line[48];
        snprintf(line, sizeof(line), hub_tr("情景 · %s", "Scene · %s"),
                 hub_model_scene_label(m->active_scene));
        lv_obj_t *sc_btn = lv_btn_create(hl);
        lv_obj_remove_style_all(sc_btn);
        lv_obj_set_width(sc_btn, LV_SIZE_CONTENT);
        lv_obj_set_height(sc_btn, LV_SIZE_CONTENT);
        lv_obj_add_event_cb(sc_btn, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_SCENES);
        lbl(sc_btn, line, p->t1, hub_font());
    }
"""
    text = re.sub(
        r"\n    \{\n       .*clim_ok = hub_climate_ui_available\(\);.*?lbl\(clim_btn, clim, clim_ok \? p->t1 : p->t3, hub_font\(\)\);\n    \}\n",
        repl,
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_ink(text: str) -> str:
    text = drop_include(text)
    repl = """
    {
        lv_obj_t *sc_btn = lv_btn_create(rail);
        lv_obj_remove_style_all(sc_btn);
        lv_obj_set_width(sc_btn, LV_PCT(100));
        lv_obj_add_event_cb(sc_btn, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_SCENES);
        lbl(sc_btn, hub_model_scene_label(m->active_scene), p->t1, hub_font());
    }
"""
    text = re.sub(
        r"\n    \{\n        const bool clim_ok = hub_climate_ui_available\(\);.*?lbl\(clim_btn, clim, clim_ok \? p->t1 : p->t3, hub_font\(\)\);\n    \}\n",
        repl,
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_pulse(text: str) -> str:
    text = drop_include(text)
    repl = """
    lv_obj_t *hero = lv_btn_create(hud);
    lv_obj_remove_style_all(hero);
    hub_apply_card(hero, false);
    theme_card_chrome(hero, false);
    hub_hud_bevel(hero, p->accent);
    lv_obj_set_flex_grow(hero, 12);
    lv_obj_set_height(hero, LV_PCT(100));
    lv_obj_add_event_cb(hero, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_ENERGY);
    lbl(hero, "ENERGY", p->accent, hub_font());
    lv_obj_align(lv_obj_get_child(hero, 0), LV_ALIGN_TOP_LEFT, 8, 8);
    char pb[24];
    snprintf(pb, sizeof(pb), "%.2f kW", (double)m->power_kw);
    lv_obj_t *pv = lv_label_create(hero);
    lv_label_set_text(pv, pb);
    hub_style_label(pv, p->accent, hub_font_clock());
    lv_obj_align(pv, LV_ALIGN_LEFT_MID, 8, 4);
    lbl(hero, "TODAY", p->t3, hub_font());
    lv_obj_align(lv_obj_get_child(hero, 2), LV_ALIGN_BOTTOM_LEFT, 8, -10);
"""
    text = re.sub(
        r"\n    lv_obj_t \*clim = lv_btn_create\(hud\);.*?lv_obj_align\(lv_obj_get_child\(clim, 2\), LV_ALIGN_BOTTOM_LEFT, 8, -10\);\n",
        repl,
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_forest(text: str) -> str:
    text = drop_include(text)
    # Replace climate hero with energy hero
    repl_hero = """
    /* Energy hero (no onboard T/RH) */
    lv_obj_t *hero = lv_btn_create(root);
    lv_obj_remove_style_all(hero);
    hub_apply_card(hero, false);
    theme_card_chrome(hero, false);
    lv_obj_set_width(hero, LV_PCT(100));
    lv_obj_set_height(hero, 120);
    lv_obj_add_event_cb(hero, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)HUB_ROUTE_ENERGY);
    lbl(hero, hub_tr("今日能耗 · 点此查看", "Today energy · tap"), p->t3, hub_font());
    lv_obj_align(lv_obj_get_child(hero, 0), LV_ALIGN_TOP_MID, 0, 14);
    char tb[24];
    snprintf(tb, sizeof(tb), "%.2f kW", (double)m->power_kw);
    lv_obj_t *tv = lv_label_create(hero);
    lv_label_set_text(tv, tb);
    hub_style_label(tv, p->accent, hub_font_clock());
    lv_obj_align(tv, LV_ALIGN_BOTTOM_MID, 0, -18);
"""
    text = re.sub(
        r"\n    /\* Climate hero.*?\n    lv_obj_align\(rv, LV_ALIGN_BOTTOM_RIGHT, -28, -18\);\n",
        repl_hero,
        text,
        count=1,
        flags=re.S,
    )
    # Replace stats row T/RH with scenes / security / bus
    repl_stats = """
    lv_obj_t *stats = lv_obj_create(root);
    lv_obj_remove_style_all(stats);
    lv_obj_set_width(stats, LV_PCT(100));
    lv_obj_set_height(stats, 48);
    lv_obj_set_flex_flow(stats, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(stats, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    const char *busv = hub_model_ok_count() == HUB_PROTO_COUNT ? "OK" : "CHK";
    const char *vals[] = { hub_model_scene_label(m->active_scene), busv,
                           m->armed ? hub_tr("布防", "Armed") : hub_tr("撤防", "Home") };
    const char *labs[] = {
        hub_tr("情景", "Scene"),
        hub_tr("总线", "Bus"),
        hub_tr("安防", "Alarm"),
    };
    hub_route_t rts[] = { HUB_ROUTE_SCENES, HUB_ROUTE_GATEWAY, HUB_ROUTE_SECURITY };
    for (int i = 0; i < 3; i++) {
        lv_obj_t *b = lv_btn_create(stats);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, 90, 48);
        lv_obj_add_event_cb(b, go_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)rts[i]);
        lv_obj_t *v = lv_label_create(b);
        lv_label_set_text(v, vals[i]);
        const lv_color_t vc = (i == 1 && hub_model_ok_count() == HUB_PROTO_COUNT) ? p->on
                              : (i == 2 && m->armed ? p->alert : p->t1);
        hub_style_label(v, vc, hub_font());
        lv_obj_align(v, LV_ALIGN_TOP_MID, 0, 2);
        lv_obj_t *l = lv_label_create(b);
        lv_label_set_text(l, labs[i]);
        hub_style_label(l, p->t3, hub_font());
        lv_obj_align(l, LV_ALIGN_BOTTOM_MID, 0, -2);
    }
"""
    text = re.sub(
        r"\n    lv_obj_t \*stats = lv_obj_create\(root\);.*?lv_obj_align\(l, LV_ALIGN_BOTTOM_MID, 0, -2\);\n    \}\n",
        repl_stats,
        text,
        count=1,
        flags=re.S,
    )
    return text


def patch_metro(text: str) -> str:
    text = drop_include(text)
    text = re.sub(
        r"\n    char sub_clim\[24\];\n",
        "\n    char sub_set[24];\n",
        text,
        count=1,
    )
    text = re.sub(
        r"    const bool clim_ok = hub_climate_ui_available\(\);\n"
        r"    if \(clim_ok\) \{\n"
        r"        snprintf\(sub_clim, sizeof\(sub_clim\), \"%.0f°/%d%%\", \(double\)hub_climate_display_temp_c\(\),\n"
        r"                 hub_climate_display_rh\(\)\);\n"
        r"    \} else \{\n"
        r"        snprintf\(sub_clim, sizeof\(sub_clim\), \"--°/--%%\"\);\n"
        r"    \}\n",
        '    snprintf(sub_set, sizeof(sub_set), "%s", hub_tr("设置", "Setup"));\n',
        text,
        count=1,
    )
    text = text.replace('hub_tr("气候", "Climate")', 'hub_tr("设置", "Settings")')
    text = text.replace("sub_clim", "sub_set")
    text = text.replace("HUB_ROUTE_SENSOR_CAL", "HUB_ROUTE_SETTINGS")
    return text


def patch_zen(text: str) -> str:
    text = drop_include(text)
    repl = """
    char sub[96];
    if (d->ac_on) {
        snprintf(sub, sizeof(sub),
                 hub_tr("%s · 设定%d°", "%s · Set %d°"),
                 on ? hub_tr("运行中", "Active") : hub_tr("静音", "Quiet"), d->ac_sp);
    } else {
        snprintf(sub, sizeof(sub), "%s",
                 on ? hub_tr("运行中", "Active") : hub_tr("静音", "Quiet"));
    }
    lv_obj_t *sub_hit = lv_btn_create(focus);
    lv_obj_remove_style_all(sub_hit);
    lv_obj_set_width(sub_hit, LV_PCT(100));
    lv_obj_set_height(sub_hit, 28);
    lv_obj_align(sub_hit, LV_ALIGN_BOTTOM_LEFT, 0, 0);
    lv_obj_add_event_cb(sub_hit, room_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)0);
    lv_obj_t *sl = lv_label_create(sub_hit);
    lv_label_set_text(sl, sub);
    hub_style_label(sl, p->t2, hub_font());
    lv_obj_align(sl, LV_ALIGN_LEFT_MID, 0, 0);
"""
    text = re.sub(
        r"\n    char sub\[96\];\n    const bool clim_ok = hub_climate_ui_available\(\);.*?lv_obj_align\(sl, LV_ALIGN_LEFT_MID, 0, 0\);\n",
        repl,
        text,
        count=1,
        flags=re.S,
    )
    return text


PATCHERS = {
    "slate": patch_slate,
    "ocean": patch_ocean,
    "sand": patch_sand,
    "bloom": patch_bloom_dusk,
    "dusk": patch_bloom_dusk,
    "ink": patch_ink,
    "pulse": patch_pulse,
    "forest": patch_forest,
    "metro": patch_metro,
    "zen": patch_zen,
}


def main() -> None:
    for root in ROOTS:
        themes = root / "ui" / "themes"
        if not themes.is_dir():
            print(f"skip missing {root}")
            continue
        for theme, fn in PATCHERS.items():
            path = themes / theme / "home.c"
            if not path.is_file():
                print(f"missing {path}")
                continue
            before = path.read_text(encoding="utf-8")
            after = fn(before)
            if after == before:
                # still try drop include if climate leftovers
                after2 = drop_include(before)
                if "hub_climate" in after2 or "SENSOR_CAL" in after2 and theme != "metro":
                    print(f"WARN no structural change: {root.name}/{theme}")
                after = after2
            path.write_text(after, encoding="utf-8", newline="\n")
            left = "hub_climate" in after or (
                "SENSOR_CAL" in after and theme not in ("metro",)
            )
            # metro intentionally had SENSOR_CAL→SETTINGS
            if theme == "metro":
                left = "hub_climate" in after or "SENSOR_CAL" in after
            print(f"{'OK' if not left else 'LEFT'} {root.name}/{theme}")


if __name__ == "__main__":
    main()
