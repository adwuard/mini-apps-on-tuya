/**
 * @file overlay.c
 * @brief Long-press-encoder global menu: 继续 / 返回桌面 / 设置 / 关于.
 */

#include "overlay.h"

#include <stdio.h>
#include <string.h>

#include "ak_kv.h"
#include "ak_statuslcd.h"
#include "i18n.h"
#include "mini_app.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#define BRI_KEY "ma.cfg.bri"
#define OV_SLIDE_MS 140U

typedef enum {
    OV_NONE = 0,
    OV_MENU,
    OV_SETTINGS,
    OV_VOLUME,
    OV_BRIGHT,
    OV_ABOUT,
} ov_level_t;

static ov_level_t s_lvl;
static int        s_sel;
static uint8_t    s_bri = 100;
static bool       s_bri_dirty;
static uint32_t   s_open_ms;

static const char *s_menu[4]     = {"返回", "返回桌面", "设置", "关于"};
static const char *s_settings[3] = {"音量", "亮度", "返回"};
#define MENU_N     (int)(sizeof(s_menu) / sizeof(s_menu[0]))
#define SETTINGS_N (int)(sizeof(s_settings) / sizeof(s_settings[0]))

void overlay_init(void)
{
    uint8_t *buf = NULL;
    size_t   len = 0;
    if (ak_kv_get(BRI_KEY, &buf, &len) == OPRT_OK && buf != NULL) {
        if (len == 1 && buf[0] >= 20 && buf[0] <= 100) {
            s_bri = buf[0];
        }
        ak_kv_free(buf);
    }
    (void)ak_statuslcd_set_brightness(s_bri);
}

static void bri_save(void)
{
    if (!s_bri_dirty) {
        return;
    }
    s_bri_dirty = false;
    (void)ak_kv_set(BRI_KEY, &s_bri, 1);
}

uint8_t overlay_brightness(void)
{
    return s_bri;
}

void overlay_brightness_set(uint8_t v)
{
    if (v < 20) {
        v = 20;
    }
    if (v > 100) {
        v = 100;
    }
    s_bri       = v;
    s_bri_dirty = true;
    (void)ak_statuslcd_set_brightness(s_bri);
    ui_invalidate();
}

void overlay_brightness_commit(void)
{
    bri_save();
}

bool overlay_active(void)
{
    return s_lvl != OV_NONE;
}

void overlay_open(void)
{
    s_lvl    = OV_MENU;
    s_sel    = 0;
    s_open_ms = tal_system_get_millisecond();
    ui_invalidate();
}

void overlay_open_about(void)
{
    s_lvl     = OV_ABOUT;
    s_sel     = 0;
    s_open_ms = tal_system_get_millisecond();
    ui_invalidate();
}

/* The open stamp can be 1-2 ms newer than the caller's clock; clamp instead
 * of wrapping to "long ago". */
static uint32_t since(uint32_t now, uint32_t start)
{
    int32_t d = (int32_t)(now - start);
    return d < 0 ? 0U : (uint32_t)d;
}

bool overlay_animating(uint32_t now_ms)
{
    /* Include one settle frame past the slide: the landing frame is the first
     * one that draws the panel content, and the anim loop must schedule it —
     * without this the menu stayed empty until the next input arrived. */
    return s_lvl != OV_NONE && since(now_ms, s_open_ms) < OV_SLIDE_MS + 60U;
}

void overlay_close(void)
{
    bri_save();
    s_lvl = OV_NONE;
    ui_invalidate();
}

static void back(void)
{
    bri_save();
    switch (s_lvl) {
    case OV_SETTINGS:
        s_lvl = OV_MENU;
        s_sel = 0;
        break;
    case OV_VOLUME:
    case OV_BRIGHT:
    case OV_ABOUT:
        s_lvl = OV_SETTINGS;
        s_sel = 0;
        break;
    default:
        s_lvl = OV_NONE;
        break;
    }
    ui_invalidate();
}

static void activate(void)
{
    switch (s_lvl) {
    case OV_MENU:
        switch (s_sel) {
        case 0:
            overlay_close();
            break;
        case 1:
            framework_close_to_launcher();
            overlay_close();
            break;
        case 2:
            s_lvl = OV_SETTINGS;
            s_sel = 0;
            break;
        default:
            s_lvl = OV_ABOUT;
            break;
        }
        break;
    case OV_SETTINGS:
        if (s_sel == 0) {
            s_lvl = OV_VOLUME;
        } else if (s_sel == 1) {
            s_lvl = OV_BRIGHT;
        } else {
            s_lvl = OV_MENU;
            s_sel = 0;
        }
        break;
    case OV_VOLUME:
    case OV_BRIGHT:
        s_lvl = OV_SETTINGS;
        s_sel = 0;
        break;
    default:
        s_lvl = OV_SETTINGS;
        s_sel = 0;
        break;
    }
    ui_invalidate();
}

void overlay_key(const char *id, ak_input_event_t ev)
{
    if (!overlay_active()) {
        return;
    }
    if (strcmp(id, "enc") == 0) {
        if (ev == AK_INPUT_EVENT_UP) {
            activate();
        } else if (ev == AK_INPUT_EVENT_LONG) {
            back();
        }
        return;
    }
    if (strcmp(id, "k6") == 0 && ev == AK_INPUT_EVENT_UP) {
        back();
    }
}

void overlay_encoder(int32_t detents)
{
    if (!overlay_active() || detents == 0) {
        return;
    }
    switch (s_lvl) {
    case OV_MENU: {
        int dir = detents > 0 ? 1 : -1;
        for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
            s_sel = (s_sel + dir + MENU_N) % MENU_N;
        }
        break;
    }
    case OV_SETTINGS: {
        int dir = detents > 0 ? 1 : -1;
        for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
            s_sel = (s_sel + dir + SETTINGS_N) % SETTINGS_N;
        }
        break;
    }
    case OV_VOLUME: {
        int v = (int)voice_get_volume() + detents * 2;
        if (v < 0) {
            v = 0;
        }
        if (v > 100) {
            v = 100;
        }
        voice_set_volume((uint8_t)v);
        break;
    }
    case OV_BRIGHT: {
        int v = (int)s_bri + detents * 2;
        if (v < 20) {
            v = 20;
        }
        if (v > 100) {
            v = 100;
        }
        s_bri = (uint8_t)v;
        s_bri_dirty = true;
        (void)ak_statuslcd_set_brightness(s_bri);
        break;
    }
    default:
        break;
    }
    ui_invalidate();
}

static void draw_items(const char *const *items, int n, int x, int y, int w)
{
    for (int i = 0; i < n; i++) {
        ui_button(x, y + i * 30, w, 26, L(items[i]), i == s_sel);
    }
}

static void draw_slider(const char *label, int value)
{
    ui_text_box(80, 90, 160, 20, label, UI_TEXT, UI_PANEL);
    ui_fill(80, 120, 160, 12, UI_BG);
    ui_frame(80, 120, 160, 12, UI_RULE);
    ui_fill(81, 121, 158 * value / 100, 10, UI_ACCENT);
    char buf[16];
    snprintf(buf, sizeof(buf), "%d%%", value);
    ui_text_center_box(80, 140, 160, 20, buf, UI_WHITE, UI_PANEL);
    ui_text_center_box(60, 172, 200, 18, L("旋转调节 · 按下返回"), UI_DIM, UI_PANEL);
}

void overlay_draw(uint32_t now_ms)
{
    if (!overlay_active()) {
        return;
    }
    const int x = 44, y = 36, w = UI_W - 88, h = 172;
    const mini_app_t *app = framework_current();
    char title[64];
    snprintf(title, sizeof(title), L("菜单 · %s"), L(app ? app->name : "桌面"));

    ui_backdrop_dim();

    uint32_t el      = since(now_ms, s_open_ms);
    bool     sliding = el < OV_SLIDE_MS;
    int      dy      = 0;
    if (sliding) {
        int32_t t = (int32_t)(el * 1000U / OV_SLIDE_MS);
        int32_t e = t * (2000 - t) / 1000; /* ease-out quad, 0..1000 */
        dy        = -(y + h) + (y + h) * e / 1000;
    }
    ui_dialog(x, y + dy, w, h, title);
    if (sliding) {
        return; /* content appears once the panel has landed */
    }

    switch (s_lvl) {
    case OV_MENU:
        draw_items(s_menu, MENU_N, x + 24, y + 34, w - 48);
        break;
    case OV_SETTINGS:
        draw_items(s_settings, SETTINGS_N, x + 24, y + 44, w - 48);
        break;
    case OV_VOLUME:
        draw_slider(L("音量"), voice_get_volume());
        break;
    case OV_BRIGHT:
        draw_slider(L("亮度"), s_bri);
        break;
    case OV_ABOUT:
        ui_text_center_box(x, y + 38, w, 18, "Mini Apps for ki-board", UI_WHITE, UI_PANEL);
        ui_text_center_box(x, y + 62, w, 16, "T5AI-Core · ST7789 320x240", UI_DIM, UI_PANEL);
        ui_text_center_box(x, y + 82, w, 16, L("14 个小应用 · 旋钮驱动"), UI_DIM, UI_PANEL);
        ui_text_center_box(x, y + 104, w, 16, L("云端语音 + 板端 MCP"), UI_ACCENT, UI_PANEL);
        ui_text_center_box(x, y + 138, w, 18, L("按下或 K6 返回"), UI_DIM, UI_PANEL);
        break;
    default:
        break;
    }
}
