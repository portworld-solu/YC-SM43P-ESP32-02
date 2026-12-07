/**
 * LVGL9 demo: ESP-EFC (lv_efc) + animated GIF (lv_gif) side-by-side modes.
 *
 * Assets under SPIFFS:
 *   /spiffs/efc/  — Emote Frame Codec clips (.efc)
 *   /spiffs/gif/  — classic GIF loops (LVGL GIF decoder)
 */
#include "efc_demo.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "esp_check.h"
#include "esp_log.h"
#include "lvgl.h"

#if __has_include("lv_efc.h")
#include "lv_efc.h"
#define EFC_DEMO_HAVE_EFC 1
#else
#define EFC_DEMO_HAVE_EFC 0
#endif

#if LV_USE_GIF
#define EFC_DEMO_HAVE_GIF 1
#else
#define EFC_DEMO_HAVE_GIF 0
#endif

static const char *TAG = "efc_demo";

#define EFC_DIR "/spiffs/efc"
#define GIF_DIR "/spiffs/gif"
#define MAX_CLIPS 32
#define PATH_MAX_LEN 160

typedef enum {
    MODE_EFC = 0,
    MODE_GIF = 1,
} demo_mode_t;

typedef struct {
    char path[PATH_MAX_LEN]; /* POSIX path for fopen / lv_efc */
    char fs_path[PATH_MAX_LEN]; /* LVGL FS path S:... for lv_gif */
    char name[64];
} clip_t;

static clip_t s_efc[MAX_CLIPS];
static int s_efc_n;
static clip_t s_gif[MAX_CLIPS];
static int s_gif_n;

static demo_mode_t s_mode = MODE_EFC;
static int s_efc_i;
static int s_gif_i;
static bool s_paused;

static lv_obj_t *s_title;
static lv_obj_t *s_info;
static lv_obj_t *s_stage;
static lv_obj_t *s_efc_player;
static lv_obj_t *s_gif_player;
static lv_obj_t *s_btn_efc;
static lv_obj_t *s_btn_gif;
static lv_timer_t *s_status_timer;
static lv_timer_t *s_defer_timer;
static int s_defer_efc = -1; /* >=0 → open this EFC index on next defer tick */
static int s_defer_gif = -1;

static bool ends_with_ci(const char *name, const char *suf)
{
    size_t n = strlen(name);
    size_t s = strlen(suf);
    return n >= s && strcasecmp(name + n - s, suf) == 0;
}

static int scan_dir(const char *dir, const char *ext, clip_t *out, int cap)
{
    int n = 0;
    DIR *d = opendir(dir);
    if (!d) {
        ESP_LOGW(TAG, "cannot open %s", dir);
        return 0;
    }
    struct dirent *de;
    while ((de = readdir(d)) != NULL && n < cap) {
        if (de->d_name[0] == '.') {
            continue;
        }
        if (strcmp(ext, ".efc") == 0) {
            if (!ends_with_ci(de->d_name, ".efc") && !ends_with_ci(de->d_name, ".efc_z")) {
                continue;
            }
        } else if (!ends_with_ci(de->d_name, ext)) {
            continue;
        }
        snprintf(out[n].path, sizeof(out[n].path), "%s/%s", dir, de->d_name);
        /*
         * LVGL POSIX driver does: open(LV_FS_POSIX_PATH + real_path).
         * PATH="/spiffs"), so the path after "S:" MUST start with '/' or we get
         * "/spiffsgif/..." instead of "/spiffs/gif/...".
         * Correct: "S:/gif/foo.gif" → real_path "/gif/foo.gif" → "/spiffs/gif/foo.gif"
         */
        if (strncmp(dir, "/spiffs", 7) == 0) {
            const char *rel = dir + 7; /* "" or "/gif" */
            if (rel[0] == '\0') {
                snprintf(out[n].fs_path, sizeof(out[n].fs_path), "S:/%s", de->d_name);
            } else {
                snprintf(out[n].fs_path, sizeof(out[n].fs_path), "S:%s/%s", rel, de->d_name);
            }
        } else {
            snprintf(out[n].fs_path, sizeof(out[n].fs_path), "S:/%s", de->d_name);
        }
        snprintf(out[n].name, sizeof(out[n].name), "%s", de->d_name);
        n++;
    }
    closedir(d);
    ESP_LOGI(TAG, "found %d clip(s) in %s (*%s)", n, dir, ext);
    return n;
}

static void set_info(const char *text)
{
    if (s_info && text) {
        lv_label_set_text(s_info, text);
    }
}

static void style_mode_btn(lv_obj_t *btn, bool active)
{
    lv_obj_set_style_bg_color(btn, lv_color_hex(active ? 0x5fc8f2 : 0x243b55), 0);
    lv_obj_set_style_text_color(lv_obj_get_child(btn, 0),
                                lv_color_hex(active ? 0x0e1c30 : 0xe2e8f0), 0);
}

static void show_player(demo_mode_t mode)
{
    s_mode = mode;
#if EFC_DEMO_HAVE_EFC
    if (s_efc_player) {
        if (mode == MODE_EFC) {
            lv_obj_set_hidden(s_efc_player, false);
        } else {
            lv_obj_set_hidden(s_efc_player, true);
            lv_efc_pause(s_efc_player);
        }
    }
#endif
#if EFC_DEMO_HAVE_GIF
    if (s_gif_player) {
        lv_obj_set_hidden(s_gif_player, mode != MODE_GIF);
    }
#endif
    if (s_btn_efc) {
        style_mode_btn(s_btn_efc, mode == MODE_EFC);
    }
    if (s_btn_gif) {
        style_mode_btn(s_btn_gif, mode == MODE_GIF);
    }
    if (s_title) {
        lv_label_set_text(s_title, mode == MODE_EFC ? "ESP-EFC  ·  LVGL9" : "GIF  ·  LVGL9");
    }
}

#if EFC_DEMO_HAVE_EFC
static void play_efc_now(int index)
{
    if (s_efc_n <= 0 || !s_efc_player) {
        set_info("No .efc in /spiffs/efc");
        return;
    }
    if (index < 0) {
        index = s_efc_n - 1;
    }
    index %= s_efc_n;
    s_efc_i = index;
    const clip_t *c = &s_efc[index];

    /* Pause first so the previous decoder is idle before a heavy reopen. */
    lv_efc_pause(s_efc_player);
    lv_efc_set_src(s_efc_player, c->path);
    if (!lv_efc_is_loaded(s_efc_player)) {
        set_info("EFC open failed");
        return;
    }
    /* Cap decode rate — reduces peak nesting with LVGL refresh. */
    lv_efc_set_frame_delay(s_efc_player, 40);
    lv_efc_set_loop_enabled(s_efc_player, true);
    lv_efc_play(s_efc_player);
    s_paused = false;
    char line[96];
    snprintf(line, sizeof(line), "%s  %ldf  #%d/%d",
             c->name, (long)lv_efc_get_total_frames(s_efc_player), index + 1, s_efc_n);
    set_info(line);
    ESP_LOGI(TAG, "EFC %s", line);
}
#endif

#if EFC_DEMO_HAVE_GIF
static void play_gif_now(int index)
{
    if (s_gif_n <= 0 || !s_gif_player) {
        set_info("No .gif in /spiffs/gif");
        return;
    }
    if (index < 0) {
        index = s_gif_n - 1;
    }
    index %= s_gif_n;
    s_gif_i = index;
    const clip_t *c = &s_gif[index];

    /* Match RGB panel; ARGB8888 default burns 4× RAM and can fail malloc. */
    lv_gif_set_color_format(s_gif_player, LV_COLOR_FORMAT_RGB565);
    lv_gif_set_src(s_gif_player, c->fs_path);
    if (!lv_gif_is_loaded(s_gif_player)) {
        /* Fallback: POSIX absolute path via custom buffer if FS path still fails */
        ESP_LOGW(TAG, "GIF FS open failed (%s), trying RAM load from %s",
                 c->fs_path, c->path);
        FILE *f = fopen(c->path, "rb");
        if (!f) {
            set_info("GIF open failed");
            ESP_LOGE(TAG, "fopen %s failed", c->path);
            return;
        }
        fseek(f, 0, SEEK_END);
        long sz = ftell(f);
        fseek(f, 0, SEEK_SET);
        static uint8_t *s_gif_blob;
        static size_t s_gif_blob_cap;
        static lv_image_dsc_t s_gif_dsc;
        if (sz <= 0 || sz > 512 * 1024) {
            fclose(f);
            set_info("GIF too large");
            return;
        }
        if ((size_t)sz > s_gif_blob_cap) {
            free(s_gif_blob);
            s_gif_blob = malloc((size_t)sz);
            s_gif_blob_cap = s_gif_blob ? (size_t)sz : 0;
        }
        if (!s_gif_blob || fread(s_gif_blob, 1, (size_t)sz, f) != (size_t)sz) {
            fclose(f);
            set_info("GIF read failed");
            return;
        }
        fclose(f);
        memset(&s_gif_dsc, 0, sizeof(s_gif_dsc));
        s_gif_dsc.data = s_gif_blob;
        s_gif_dsc.data_size = (uint32_t)sz;
        lv_gif_set_src(s_gif_player, &s_gif_dsc);
        if (!lv_gif_is_loaded(s_gif_player)) {
            set_info("GIF decode failed");
            ESP_LOGE(TAG, "lv_gif RAM load failed for %s", c->name);
            return;
        }
    }

    lv_obj_set_hidden(s_gif_player, false);
    lv_gif_restart(s_gif_player);
    s_paused = false;
    char line[96];
    snprintf(line, sizeof(line), "%s  %ldf  #%d/%d",
             c->name, (long)lv_gif_get_frame_count(s_gif_player), index + 1, s_gif_n);
    set_info(line);
    ESP_LOGI(TAG, "GIF %s (%s)", line, c->fs_path);
}
#endif

static void defer_open_cb(lv_timer_t *t)
{
    (void)t;
    if (s_defer_timer) {
        lv_timer_delete(s_defer_timer);
        s_defer_timer = NULL;
    }
#if EFC_DEMO_HAVE_EFC
    if (s_defer_efc >= 0) {
        int idx = s_defer_efc;
        s_defer_efc = -1;
        play_efc_now(idx);
        return;
    }
#endif
#if EFC_DEMO_HAVE_GIF
    if (s_defer_gif >= 0) {
        int idx = s_defer_gif;
        s_defer_gif = -1;
        play_gif_now(idx);
    }
#endif
}

/** Schedule open outside the touch/event stack (lv_efc open is stack-heavy). */
static void schedule_open(demo_mode_t mode, int index)
{
    set_info("opening…");
#if EFC_DEMO_HAVE_EFC
    if (mode == MODE_EFC) {
        s_defer_efc = index;
        s_defer_gif = -1;
    } else
#endif
    {
        s_defer_gif = index;
        s_defer_efc = -1;
    }
    if (s_defer_timer) {
        lv_timer_delete(s_defer_timer);
        s_defer_timer = NULL;
    }
    s_defer_timer = lv_timer_create(defer_open_cb, 20, NULL);
    lv_timer_set_repeat_count(s_defer_timer, 1);
}

static void reload_current(void)
{
#if EFC_DEMO_HAVE_EFC
    if (s_mode == MODE_EFC) {
        schedule_open(MODE_EFC, s_efc_i);
        return;
    }
#endif
#if EFC_DEMO_HAVE_GIF
    schedule_open(MODE_GIF, s_gif_i);
#endif
}

static void step_clip(int delta)
{
#if EFC_DEMO_HAVE_EFC
    if (s_mode == MODE_EFC) {
        int idx = s_efc_i + delta;
        if (s_efc_n > 0) {
            if (idx < 0) {
                idx = s_efc_n - 1;
            }
            idx %= s_efc_n;
        }
        schedule_open(MODE_EFC, idx);
        return;
    }
#endif
#if EFC_DEMO_HAVE_GIF
    int idx = s_gif_i + delta;
    if (s_gif_n > 0) {
        if (idx < 0) {
            idx = s_gif_n - 1;
        }
        idx %= s_gif_n;
    }
    schedule_open(MODE_GIF, idx);
#endif
}

static void on_mode(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) {
        return;
    }
    demo_mode_t m = (demo_mode_t)(intptr_t)lv_event_get_user_data(e);
    show_player(m);
    reload_current();
}

static void on_ctrl(lv_event_t *e)
{
    if (lv_event_get_code(e) != LV_EVENT_CLICKED) {
        return;
    }
    intptr_t tag = (intptr_t)lv_event_get_user_data(e);
    if (tag == 1) {
        step_clip(-1);
    } else if (tag == 2) {
        step_clip(+1);
    } else if (tag == 3) {
        s_paused = !s_paused;
#if EFC_DEMO_HAVE_EFC
        if (s_mode == MODE_EFC && s_efc_player) {
            if (s_paused) {
                lv_efc_pause(s_efc_player);
            } else {
                lv_efc_resume(s_efc_player);
            }
        }
#endif
#if EFC_DEMO_HAVE_GIF
        if (s_mode == MODE_GIF && s_gif_player) {
            /* lv_gif has no pause API in all versions — restart / hide as fallback */
            if (s_paused) {
                lv_obj_set_hidden(s_gif_player, true);
            } else {
                lv_obj_set_hidden(s_gif_player, false);
                schedule_open(MODE_GIF, s_gif_i);
            }
        }
#endif
        set_info(s_paused ? "Paused" : "Playing");
    }
}

static void status_tick(lv_timer_t *t)
{
    (void)t;
#if EFC_DEMO_HAVE_EFC
    if (s_mode == MODE_EFC && s_efc_player && lv_efc_is_loaded(s_efc_player) && !s_paused) {
        char line[96];
        snprintf(line, sizeof(line), "%s  %lu fps  f%ld/%ld",
                 s_efc[s_efc_i].name,
                 (unsigned long)lv_efc_get_fps(s_efc_player),
                 (long)lv_efc_get_current_frame(s_efc_player) + 1,
                 (long)lv_efc_get_total_frames(s_efc_player));
        set_info(line);
    }
#endif
}

static lv_obj_t *make_btn(lv_obj_t *parent, const char *txt, intptr_t tag,
                          lv_event_cb_t cb, lv_align_t align, lv_coord_t x, lv_coord_t y)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_size(btn, 110, 42);
    lv_obj_align(btn, align, x, y);
    lv_obj_set_style_bg_color(btn, lv_color_hex(0x243b55), 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_add_event_cb(btn, cb, LV_EVENT_CLICKED, (void *)tag);
    lv_obj_t *lab = lv_label_create(btn);
    lv_label_set_text(lab, txt);
    lv_obj_set_style_text_color(lab, lv_color_hex(0xe2e8f0), 0);
    lv_obj_center(lab);
    return btn;
}

esp_err_t efc_demo_start(void)
{
    /* Caller holds lvgl_port_lock. */

    s_efc_n = scan_dir(EFC_DIR, ".efc", s_efc, MAX_CLIPS);
    s_gif_n = scan_dir(GIF_DIR, ".gif", s_gif, MAX_CLIPS);

    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    lv_obj_set_style_bg_color(scr, lv_color_hex(0x0e1c30), 0);

    s_title = lv_label_create(scr);
    lv_obj_set_style_text_color(s_title, lv_color_hex(0xf2b85f), 0);
    lv_obj_set_style_text_font(s_title, &lv_font_montserrat_18, 0);
    lv_obj_align(s_title, LV_ALIGN_TOP_MID, 0, 8);
    lv_label_set_text(s_title, "ESP-EFC  ·  LVGL9");

    s_info = lv_label_create(scr);
    lv_obj_set_style_text_color(s_info, lv_color_hex(0x9ec3e6), 0);
    lv_obj_set_style_text_font(s_info, &lv_font_montserrat_12, 0);
    lv_obj_set_width(s_info, 440);
    lv_label_set_long_mode(s_info, LV_LABEL_LONG_SCROLL_CIRCULAR);
    lv_obj_align(s_info, LV_ALIGN_TOP_MID, 0, 36);
    lv_label_set_text(s_info, "Emote Frame Codec + GIF");

    /* Mode switch */
    s_btn_efc = make_btn(scr, "EFC", (intptr_t)MODE_EFC, on_mode, LV_ALIGN_TOP_LEFT, 16, 58);
    s_btn_gif = make_btn(scr, "GIF", (intptr_t)MODE_GIF, on_mode, LV_ALIGN_TOP_RIGHT, -16, 58);
    lv_obj_set_size(s_btn_efc, 90, 36);
    lv_obj_set_size(s_btn_gif, 90, 36);

    s_stage = lv_obj_create(scr);
    lv_obj_set_size(s_stage, 360, 300);
    lv_obj_align(s_stage, LV_ALIGN_CENTER, 0, -10);
    lv_obj_set_style_bg_color(s_stage, lv_color_hex(0x16263f), 0);
    lv_obj_set_style_border_color(s_stage, lv_color_hex(0x5fc8f2), 0);
    lv_obj_set_style_border_width(s_stage, 2, 0);
    lv_obj_set_style_radius(s_stage, 12, 0);
    lv_obj_set_style_pad_all(s_stage, 4, 0);
    lv_obj_set_scrollable(s_stage, false);

#if EFC_DEMO_HAVE_EFC
    s_efc_player = lv_efc_create(s_stage);
    lv_obj_set_size(s_efc_player, 320, 280);
    lv_obj_center(s_efc_player);
#else
    s_efc_player = NULL;
#endif

#if EFC_DEMO_HAVE_GIF
    s_gif_player = lv_gif_create(s_stage);
    lv_gif_set_color_format(s_gif_player, LV_COLOR_FORMAT_RGB565);
    lv_obj_center(s_gif_player);
    lv_obj_set_hidden(s_gif_player, true);
#else
    s_gif_player = NULL;
#endif

    make_btn(scr, "Prev", 1, on_ctrl, LV_ALIGN_BOTTOM_MID, -130, -12);
    make_btn(scr, "Pause", 3, on_ctrl, LV_ALIGN_BOTTOM_MID, 0, -12);
    make_btn(scr, "Next", 2, on_ctrl, LV_ALIGN_BOTTOM_MID, 130, -12);

    show_player(MODE_EFC);
#if EFC_DEMO_HAVE_EFC
    if (s_efc_n > 0) {
        schedule_open(MODE_EFC, 0);
    } else {
        set_info("No EFC — try GIF tab / convert assets");
        if (s_gif_n > 0) {
            show_player(MODE_GIF);
            schedule_open(MODE_GIF, 0);
        }
    }
#elif EFC_DEMO_HAVE_GIF
    show_player(MODE_GIF);
    if (s_gif_n > 0) {
        schedule_open(MODE_GIF, 0);
    }
#else
    set_info("Rebuild with LVGL9 + esp_efc_codec + LV_USE_GIF");
#endif

    if (!s_status_timer) {
        s_status_timer = lv_timer_create(status_tick, 500, NULL);
    }

    return ESP_OK;
}
