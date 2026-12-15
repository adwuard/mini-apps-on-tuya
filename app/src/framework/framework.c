/**
 * @file framework.c
 * @brief Mini App framework: launcher, input routing, render pipeline.
 */

#include "mini_app.h"

#include <stdio.h>
#include <string.h>

#include "ak_gfx.h"
#include "ak_input.h"
#include "ak_leds.h"
#include "ak_statuslcd.h"
#include "clockutil.h"
#include "event_store.h"
#include "habit_store.h"
#include "i18n.h"
#include "note_store.h"
#include "overlay.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#ifndef PROJECT_VERSION
#define PROJECT_VERSION "0.0.0"
#endif

/* ---- launcher grid ----------------------------------------------------- */

#define L_COLS   5
#define L_ROWS   3
#define L_CELLS  (L_COLS * L_ROWS) /* 14 apps + the About card */
#define L_CARD_W 56
#define L_CARD_H 62
#define L_GAP_X  6
#define L_GAP_Y  6
#define L_X0     ((UI_W - (L_COLS * L_CARD_W + (L_COLS - 1) * L_GAP_X)) / 2)
#define L_Y0     24
#define ABOUT_IDX (L_CELLS - 1)

/* ---- motion ------------------------------------------------------------ */

#define RING_MS        60U /* selection ring glide; fast spins snap instead */
#define RING_BREATH_MS 240U /* short glow after a move (was 800, felt laggy) */
#define WIPE_MS        160U /* app transition scanline wipe */
#define MICRO_PERIOD   2600U /* selected icon hops once per period */
#define MICRO_MS       150U
#define LED_HUE        17   /* wheel step: blue->magenta, violet */

/* Bisect switch: LED effects drive the WS2812 chain (SPI1 DMA) while the
 * transition wipe flushes frames over SPI0. Set to 0 to rule the LED path
 * out when isolating a freeze that follows an app transition. */
#ifndef AK_LED_FX
#define AK_LED_FX 0
#endif

enum { FX_NONE = 0, FX_ENTER, FX_SEL };

static int      s_sel_from;
static uint32_t s_ring_ms;
static uint32_t s_wipe_ms;
static uint32_t s_anim_next;
static uint8_t  s_led_fx;
#if AK_LED_FX
static uint32_t s_led_ms;
static uint32_t s_led_next;
static uint8_t  s_led_idx;
#endif
static volatile int s_req_app = -1;
static bool     s_ptt_off;
static bool     s_enc_held;

static uint32_t now_ms(void)
{
    return tal_system_get_millisecond();
}

/* Input callbacks stamp slightly later than the main loop's `now`; treat a
 * start time in the future as "just started" instead of wrapping. */
static uint32_t since(uint32_t now, uint32_t start)
{
    int32_t d = (int32_t)(now - start);
    return d < 0 ? 0U : (uint32_t)d;
}

static int ease_out(uint32_t el, uint32_t dur)
{
    int32_t t = (int32_t)(el * 1000U / dur);
    if (t > 1000) {
        t = 1000;
    }
    return (int)(t * (2000 - t) / 1000);
}

static int card_x(int idx)
{
    return L_X0 + (idx % L_COLS) * (L_CARD_W + L_GAP_X);
}

static int card_y(int idx)
{
    return L_Y0 + (idx / L_COLS) * (L_CARD_H + L_GAP_Y);
}

static void led_fx_tick(uint32_t now)
{
#if AK_LED_FX == 0
    (void)now;
    s_led_fx = FX_NONE;
    return;
#else
    if (s_led_fx == FX_NONE) {
        return;
    }
    if (!ak_leds_available()) {
        s_led_fx = FX_NONE;
        return;
    }
    if ((int32_t)(now - s_led_next) < 0) {
        return;
    }
    s_led_next  = now + 25U;
    uint32_t el = since(now, s_led_ms);
    if (s_led_fx == FX_ENTER) {
        if (el >= 8U * 40U + 160U) {
            ak_leds_clear();
            (void)ak_leds_show();
            s_led_fx = FX_NONE;
            return;
        }
        int head = (int)(el / 40U);
        for (int i = 0; i < AK_LEDS_COUNT; i++) {
            int     d   = head - i;
            uint8_t lvl = (d >= 0 && d <= 2) ? (uint8_t)(26 - d * 9) : 0;
            ak_leds_set_hue((uint32_t)i, LED_HUE, lvl);
        }
        (void)ak_leds_show();
    } else {
        if (el >= 360U) {
            ak_leds_clear();
            (void)ak_leds_show();
            s_led_fx = FX_NONE;
            return;
        }
        ak_leds_set_hue(s_led_idx, LED_HUE, (uint8_t)(16U - el / 24U));
        (void)ak_leds_show();
    }
#endif /* AK_LED_FX */
}

static void led_fx_start(uint8_t fx, uint8_t idx)
{
#if AK_LED_FX == 0
    (void)fx;
    (void)idx;
    return;
#else
    if (!ak_leds_available()) {
        return;
    }
    s_led_fx  = fx;
    s_led_idx = idx;
    s_led_ms  = now_ms();
    led_fx_tick(s_led_ms);
#endif
}

static const mini_app_t *const s_apps[] = {
    &calendar_app,
    &todo_app,
    &game2048_app,
    &cat_app,
    &settings_app,
    &weather_app,
    &sounds_app,
    &focus_app,
    &snake_app,
    &tetris_app,
    &clock_app,
    &habit_app,
    &spinner_app,
    &notes_app,
};
#define APP_COUNT ((int)(sizeof(s_apps) / sizeof(s_apps[0])))

static int      s_cur = -1; /* -1 = launcher */
static int      s_sel;
static bool     s_ptt_held;
static bool     s_toast_was;
static bool     s_bubble_was;
static uint32_t s_voice_seen;

/* ---- launcher drawing -------------------------------------------------- */

/*
 * Icons are 16x16 pixel-art grids (2x2 px per cell, so 32x32 on screen),
 * one char per cell: p lilac, d deep lilac, w white, plus one functional
 * spot colour per app (a amber, g mint, o orange, b blue, c cream, r red).
 */
static uint16_t icon_color(char ch)
{
    switch (ch) {
    case 'p':
        return UI_ACCENT;
    case 'd':
        return UI_ACCENT_DEEP;
    case 'w':
        return UI_WHITE;
    case 'a':
        return AK_PAL_RGB(0xF2, 0xC4, 0x6A);
    case 'g':
        return AK_PAL_RGB(0x5F, 0xE0, 0xA0);
    case 'o':
        return AK_PAL_RGB(0xF5, 0x80, 0x48);
    case 'b':
        return AK_PAL_RGB(0x6F, 0xA8, 0xFF);
    case 'c':
        return AK_PAL_RGB(0xF2, 0xE6, 0xC8);
    case 'r':
        return AK_PAL_RGB(0xF2, 0x5C, 0x36);
    default:
        return 0;
    }
}

static void icon_draw(const char *const *rows, int cx, int cy)
{
    int x0 = cx - 16;
    int y0 = cy - 16;
    for (int r = 0; r < 16; r++) {
        const char *row = rows[r];
        for (int c = 0; c < 16;) {
            uint16_t col = icon_color(row[c]);
            if (col == 0) {
                c++;
                continue;
            }
            int n = 1;
            while (c + n < 16 && icon_color(row[c + n]) == col) {
                n++;
            }
            ui_fill(x0 + c * 2, y0 + r * 2, n * 2, 2, col);
            c += n;
        }
    }
}

static const char *const ICON_CALENDAR[16] = {
    "................",
    "....ww....ww....",
    "..pppppppppppp..",
    ".pppppppppppppp.",
    ".pddddddddddddp.",
    ".pddddddddddddp.",
    ".pppppppppppppp.",
    ".pppwppwppwpppp.",
    ".pppwppwppwpppp.",
    ".pppppppppppppp.",
    ".pppwppappwpppp.",
    ".pppwppwppwpppp.",
    ".pppppppppppppp.",
    "..dddddddddddd..",
    "................",
    "................",
};

static const char *const ICON_TODO[16] = {
    "................",
    "..pppppppppppp..",
    "..pddddddddddp..",
    "..pppppppppppp..",
    "..ppwgpppppppp..",
    "..ppgwpppppppp..",
    "..pppppppppppp..",
    "..ppwwpppppppp..",
    "..ppppwwwwwwpp..",
    "..pppppppppppp..",
    "..ppwwpppppppp..",
    "..ppppwwwwwwpp..",
    "..pppppppppppp..",
    "..dddddddddddd..",
    "................",
    "................",
};

static const char *const ICON_2048[16] = {
    "................",
    "................",
    "................",
    "...aaaaa.ooooo..",
    "...aaaaa.ooooo..",
    "...aaaaa.ooooo..",
    "...aaaaa.ooooo..",
    "...aaaaa.ooooo..",
    "................",
    "...ppwpp.ddddd..",
    "...ppppp.ddddd..",
    "...ppppp.ddddd..",
    "...ppppp.ddddd..",
    "...ppppp.ddddd..",
    "................",
    "................",
};

static const char *const ICON_CAT[16] = {
    "................",
    "...cc....cc.....",
    "..cccc..cccc....",
    "..cccccccccc....",
    ".cccccccccccc...",
    ".ccbbccccbbcc...",
    ".ccbbccccbbcc...",
    ".cccccwwccccc...",
    ".cccccccccccc...",
    "..cccccccccc....",
    "...cccccccc.....",
    "...cccccccc.....",
    "...cdcccccdc....",
    "....dddddd......",
    "................",
    "................",
};

static const char *const ICON_SETTINGS[16] = {
    ".....www........",
    ".....www........",
    "......ppppp.....",
    ".wwp..ppppp..pww",
    ".wwpppppppppppww",
    ".wwpppppppppppww",
    ".wwppp.....pppww",
    ".wwpp.......ppww",
    ".wwppp.....pppww",
    ".wwpppppppppppww",
    ".wwpppppppppppww",
    ".wwp..ppppp..pww",
    "......ppppp.....",
    ".....www........",
    ".....www........",
    "................",
};

static const char *const ICON_WEATHER[16] = {
    ".....a..........",
    "................",
    "....aaaaa.......",
    "...aaaaaaa......",
    "...aaaaaaa......",
    "...aaaaaaa..a...",
    "....aaaaa.......",
    "................",
    "...pppppp.......",
    "..ppppppppp.....",
    ".ppppppppppp....",
    ".pppppppppppp...",
    "..wwwwwwwwww....",
    "..dddddddddd....",
    "................",
    "................",
};

static const char *const ICON_SOUNDS[16] = {
    "................",
    "..pppppppppppp..",
    "..pppppppddddp..",
    "..pppppppdaadp..",
    "..pppppppddddp..",
    "..pppppppppppp..",
    "..ppddddddpppp..",
    "..pddddddddppp..",
    "..pddpddpdddpp..",
    "..pddddddddppp..",
    "..ppddddddpppp..",
    "..ppppppppprpp..",
    "..pppppppppppp..",
    "..dddddddddddd..",
    "................",
    "................",
};

static const char *const ICON_FOCUS[16] = {
    ".......ww.......",
    ".......ww.......",
    "................",
    "....pppppppp....",
    "..pppppppppppp..",
    ".ppp........ppp.",
    ".pp.....r....pp.",
    ".pp.....r....pp.",
    ".pp..........pp.",
    ".ppp........ppp.",
    "..pppppppppppp..",
    "....pppppppp....",
    "................",
    "................",
    "................",
    "................",
};

static const char *const ICON_SNAKE[16] = {
    "................",
    "................",
    "...pppppppp.....",
    "...pppppppp.....",
    "..........ppp...",
    "..........ppp...",
    "..........ppp...",
    "..ppppppppppp...",
    "..ppwpppppppp...",
    "..pppppp......g.",
    "..ppp......rr...",
    "...........rr...",
    "................",
    "................",
    "................",
    "................",
};

static const char *const ICON_TETRIS[16] = {
    "............aa..",
    "............aa..",
    "......pppp......",
    "......pppp......",
    ".wpppppppp......",
    "..pppppppp......",
    "................",
    "....dddd........",
    "....dddd........",
    "..dddddddd......",
    "..dddddddd......",
    "................",
    "................",
    "................",
    "................",
    "................",
};

static const char *const ICON_CLOCK[16] = {
    "....ww....ww....",
    "...wwww..wwww...",
    ".....pppppp.....",
    "...pppppppppp...",
    "..pppppppppppp..",
    "..pppppwwppppp..",
    ".ppppppwwpppppp.",
    ".ppppppwwwwpppp.",
    ".ppppppwwpppppp.",
    ".pppppppppppppp.",
    "..pppppppppppp..",
    "...pppppppppp...",
    "....dddddddd....",
    "................",
    "................",
    "................",
};

static const char *const ICON_HABIT[16] = {
    "................",
    "................",
    ".....pppppp.....",
    "...pppppppppp...",
    "..pppppppppppp..",
    ".ppppppppppgppp.",
    ".pppppppppgpppp.",
    ".pppgppppgppppp.",
    ".ppppgppgpppppp.",
    ".pppppggppppppp.",
    "..pppppppppppp..",
    "...pppppppppp...",
    ".....dddddd.....",
    "................",
    "................",
    "................",
};

static const char *const ICON_SPINNER[16] = {
    ".......aa.......",
    "......aaaa......",
    ".....aaaaaa.....",
    ".....pppddd.....",
    "...pppppddddd...",
    "..ppppppdddddd..",
    "..ppppppdddddd..",
    "..pppppwwddddd..",
    "..pppppwwddddd..",
    "..ppppppdddddd..",
    "..ppppppdddddd..",
    "...pppppddddd...",
    ".....pppddd.....",
    "................",
    "................",
    "................",
};

static const char *const ICON_NOTES[16] = {
    "......bbbb......",
    ".....dddddddddd.",
    ".....dddddddddd.",
    ".ppppppppppppdd.",
    ".ppppppppppppdd.",
    ".ppwwwwwwwwppdd.",
    ".ppppppppppppdd.",
    ".ppwwwwwwppppdd.",
    ".ppppppppppppdd.",
    ".ppwwwwwwwwppdd.",
    ".ppppppppppppdd.",
    ".ppppppppppppdd.",
    ".pppppppppppp...",
    "..dddddddddd....",
    "................",
    "................",
};

static const char *const ICON_ABOUT[16] = {
    "................",
    "................",
    ".....pppppp.....",
    "...pppppppppp...",
    "..pppppwwppppp..",
    ".ppppppwwpppppp.",
    ".pppppppppppppp.",
    ".ppppppwwpppppp.",
    ".ppppppwwpppppp.",
    ".ppppppwwpppppp.",
    "..pppppwwppppp..",
    "...pppppppppp...",
    ".....pppppp.....",
    "................",
    "................",
    "................",
};

static const char *const *const s_icons[L_CELLS] = {
    ICON_CALENDAR,
    ICON_TODO,
    ICON_2048,
    ICON_CAT,
    ICON_SETTINGS,
    ICON_WEATHER,
    ICON_SOUNDS,
    ICON_FOCUS,
    ICON_SNAKE,
    ICON_TETRIS,
    ICON_CLOCK,
    ICON_HABIT,
    ICON_SPINNER,
    ICON_NOTES,
    ICON_ABOUT,
};
_Static_assert(sizeof(s_icons) / sizeof(s_icons[0]) == L_CELLS, "icon table size");

static void ring_corners(int x, int y, int w, int h, uint16_t c)
{
    const int leg = 9;
    ui_fill(x - 1, y - 1, leg, 2, c);
    ui_fill(x - 1, y - 1, 2, leg, c);
    ui_fill(x + w - leg + 1, y - 1, leg, 2, c);
    ui_fill(x + w - 1, y - 1, 2, leg, c);
    ui_fill(x - 1, y + h - 1, leg, 2, c);
    ui_fill(x - 1, y + h - leg + 1, 2, leg, c);
    ui_fill(x + w - leg + 1, y + h - 1, leg, 2, c);
    ui_fill(x + w - 1, y + h - leg + 1, 2, leg, c);
}

static void launcher_draw(uint32_t now)
{
    ui_title("Mini Apps", L(voice_state_str()));

    int y_today, m_today, d_today, wd, hh, mi;
    clock_now(&y_today, &m_today, &d_today, &wd, &hh, &mi);
    int cal_n   = store_cal_count_day(y_today, m_today, d_today);
    int todo_n  = store_todo_open_count();
    int habit_n = habit_undone_today();
    int note_n  = note_count();

    /* The selected icon hops every MICRO_PERIOD to keep the desk alive. */
    int hop = 0;
    if (s_cur < 0) {
        uint32_t ph = now % MICRO_PERIOD;
        hop         = ph < 45U ? 1 : ph < 90U ? 2 : ph < 135U ? 1 : 0;
    }

    for (int i = 0; i < L_CELLS; i++) {
        bool sel = (i == s_sel);
        int  x   = card_x(i);
        int  y   = card_y(i);
        uint16_t bg = sel ? UI_SEL : UI_PANEL;
        ui_fill(x, y, L_CARD_W, L_CARD_H, bg);
        ui_frame(x, y, L_CARD_W, L_CARD_H, sel ? UI_ACCENT_DEEP : UI_RULE);
        icon_draw(s_icons[i], x + L_CARD_W / 2, y + 18 - (sel ? hop : 0));

        const char *name = (i < APP_COUNT) ? L(s_apps[i]->name) : L("关于");
        ui_text_center_box(x, y + 33, L_CARD_W, 14, name, sel ? UI_WHITE : UI_TEXT, bg);

        char badge[24] = "";
        if (i == 0 && cal_n > 0) {
            snprintf(badge, sizeof(badge), L("今日%d"), cal_n);
        } else if (i == 1 && todo_n > 0) {
            snprintf(badge, sizeof(badge), L("待办%d"), todo_n);
        } else if (i == 11 && habit_n > 0) {
            snprintf(badge, sizeof(badge), L("习惯%d"), habit_n);
        } else if (i == 13 && note_n > 0) {
            snprintf(badge, sizeof(badge), L("便签%d"), note_n);
        } else if (i == ABOUT_IDX) {
            snprintf(badge, sizeof(badge), "v%s", PROJECT_VERSION);
        }
        if (badge[0] != '\0') {
            ui_text_center_box(x, y + 47, L_CARD_W, 12, badge, sel ? UI_ACCENT : UI_DIM, bg);
        }
    }

    /* Selection ring: glides from the previous card, then breathes briefly. */
    uint32_t el = since(now, s_ring_ms);
    int      tx = card_x(s_sel), ty = card_y(s_sel);
    int      px = tx, py = ty;
    if (el < RING_MS) {
        int e = ease_out(el, RING_MS);
        px    = card_x(s_sel_from) + (tx - card_x(s_sel_from)) * e / 1000;
        py    = card_y(s_sel_from) + (ty - card_y(s_sel_from)) * e / 1000;
    }
    uint16_t rc = UI_ACCENT;
    if (el < RING_BREATH_MS && ((el / 120U) & 1U)) {
        rc = UI_ACCENT_DEEP;
    }
    int rx = px - 3, ry = py - 3, rw = L_CARD_W + 6, rh = L_CARD_H + 6;
    ui_frame(rx, ry, rw, rh, rc);
    ui_frame(rx + 1, ry + 1, rw - 2, rh - 2, rc);
    int pop = (el >= RING_MS && el < RING_MS + 120U) ? 1 : 0;
    ring_corners(rx - pop, ry - pop, rw + 2 * pop, rh + 2 * pop, UI_WHITE);

    ui_hints(L("旋转选择 按下进入"), L("长按编码器=菜单 K6=语音"));
}

/* ---- framework --------------------------------------------------------- */

void framework_init(void)
{
    s_cur     = -1;
    s_sel     = 0;
    s_req_app = -1;
    s_ptt_off = false;
    s_enc_held = false;
    overlay_init();
    ui_invalidate();
}

const mini_app_t *framework_current(void)
{
    return (s_cur >= 0) ? s_apps[s_cur] : NULL;
}

void framework_enter_app(int index)
{
    if (index < 0 || index >= APP_COUNT) {
        return;
    }
    if (s_cur >= 0 && s_apps[s_cur]->leave != NULL) {
        s_apps[s_cur]->leave();
    }
    s_cur = index;
    s_sel = index;
    PR_NOTICE("dbg: enter app %d begin", index);
    if (s_apps[s_cur]->enter != NULL) {
        s_apps[s_cur]->enter();
    }
    s_voice_seen = 0;
    s_wipe_ms    = now_ms();
    led_fx_start(FX_ENTER, 0);
    ui_invalidate();
    PR_NOTICE("dbg: enter app %d done", index);
}

void framework_close_to_launcher(void)
{
    if (s_cur >= 0) {
        if (s_apps[s_cur]->leave != NULL) {
            s_apps[s_cur]->leave();
        }
        s_cur = -1;
    }
    s_wipe_ms = now_ms();
    ui_invalidate();
}

void framework_open_overlay(void)
{
    overlay_open();
}

void framework_request_app(int index)
{
    if (index >= 0 && index < APP_COUNT) {
        s_req_app = index;
    }
}

static bool str_ci_eq(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        char ca = (*a >= 'A' && *a <= 'Z') ? (char)(*a + 32) : *a;
        char cb = (*b >= 'A' && *b <= 'Z') ? (char)(*b + 32) : *b;
        if (ca != cb) {
            return false;
        }
        a++;
        b++;
    }
    return *a == '\0' && *b == '\0';
}

int framework_find_app(const char *name)
{
    if (name == NULL || name[0] == '\0') {
        return -1;
    }
    for (int i = 0; i < APP_COUNT; i++) {
        if (str_ci_eq(name, s_apps[i]->id) || strcmp(name, s_apps[i]->name) == 0 ||
            str_ci_eq(name, L(s_apps[i]->name))) {
            return i;
        }
    }
    return -1;
}

void framework_ptt_suppress(bool on)
{
    s_ptt_off = on;
}

static void launcher_activate(int idx)
{
    if (idx == ABOUT_IDX) {
        overlay_open_about();
        return;
    }
    framework_enter_app(idx);
}

void framework_key(const char *id, ak_input_event_t ev, uint32_t held_ms)
{
    PR_NOTICE("dbg: key %s ev %d held %u cur %d", id, (int)ev, (unsigned)held_ms, s_cur);
    /* The encoder switch owns two gestures: press = enter/confirm, hold = the
     * global menu. The release that ends a hold must not reach the menu (it
     * would immediately activate its first item) nor the app underneath. */
    if (strcmp(id, "enc") == 0) {
        if (ev == AK_INPUT_EVENT_LONG) {
            s_enc_held = true;
            if (overlay_active()) {
                overlay_key(id, ev);
            } else {
                overlay_open();
            }
            return;
        }
        if (ev == AK_INPUT_EVENT_UP) {
            if (s_enc_held) {
                s_enc_held = false;
                return;
            }
            clock_alarm_dismiss();
            if (overlay_active()) {
                overlay_key(id, ev);
            } else if (s_cur < 0) {
                launcher_activate(s_sel);
            } else if (s_apps[s_cur]->encoder_click != NULL) {
                s_apps[s_cur]->encoder_click();
            }
            return;
        }
        return;
    }

    if (overlay_active()) {
        overlay_key(id, ev);
        return;
    }

    if (id[0] != 'k' || id[1] < '1' || id[1] > '6') {
        return;
    }
    int k = id[1] - '0';

    clock_alarm_dismiss();

    /* K6: long-press talks anywhere; a quick tap still reaches the app
     * (K6 actions are release-triggered everywhere), and the release that
     * follows a PTT hold is swallowed so no action fires. */
    if (k == 6 && !s_ptt_off) {
        if (ev == AK_INPUT_EVENT_LONG) {
            if (!s_ptt_held) {
                s_ptt_held = true;
                voice_ptt_start();
            }
            return;
        }
        if (ev == AK_INPUT_EVENT_UP && s_ptt_held) {
            s_ptt_held = false;
            voice_ptt_stop();
            return;
        }
    }

    if (s_cur < 0) {
        if (ev == AK_INPUT_EVENT_UP && k <= 5) {
            framework_enter_app(k - 1);
        }
        return;
    }
    if (s_apps[s_cur]->key != NULL) {
        s_apps[s_cur]->key(k, ev, held_ms);
    }
}

void framework_encoder(int32_t detents)
{
    if (detents == 0) {
        return;
    }
    PR_NOTICE("dbg: enc %d cur %d", (int)detents, s_cur);
    if (overlay_active()) {
        overlay_encoder(detents);
        return;
    }
    if (s_cur < 0) {
        int dir = detents > 0 ? 1 : -1;
        int old = s_sel;
        for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
            s_sel = (s_sel + dir + L_CELLS) % L_CELLS;
        }
        if (s_sel != old) {
            uint32_t now = now_ms();
            /* A burst of detents (previous move still gliding) jumps straight
             * to the new card instead of restarting the glide every tick, so
             * a fast spin tracks the knob instead of chasing it. */
            s_sel_from = since(now, s_ring_ms) < RING_MS ? s_sel : old;
            s_ring_ms  = now;
            led_fx_start(FX_SEL, (uint8_t)((uint32_t)s_sel * AK_LEDS_COUNT / L_CELLS));
        }
        ui_invalidate();
        return;
    }
    if (s_apps[s_cur]->encoder != NULL) {
        s_apps[s_cur]->encoder(detents);
    }
}

static void wipe_overlay(uint32_t now)
{
    if (s_wipe_ms == 0) {
        return;
    }
    uint32_t el = since(now, s_wipe_ms);
    if (el >= WIPE_MS) {
        s_wipe_ms = 0;
        return;
    }
    static const int stride[4] = {2, 4, 6, 10};
    int step                   = (int)(el * 4U / WIPE_MS);
    int s                      = stride[step > 3 ? 3 : step];
    for (int y = 0; y < UI_H; y += s) {
        ui_hline(0, y, UI_W, UI_BG);
    }
}

static uint32_t s_dbg_draw_ms;
static uint32_t s_dbg_flush_ms;
static uint32_t s_dbg_renders;

static void render(uint32_t now_ms)
{
    uint32_t t0 = tal_system_get_millisecond();
    ui_frame_clear();
    if (s_cur < 0) {
        launcher_draw(now_ms);
    } else {
        s_apps[s_cur]->draw();
    }
    wipe_overlay(now_ms);
    voice_bubble_draw(now_ms);
    overlay_draw(now_ms);
    (void)ui_toast_draw(now_ms);
    uint32_t t1 = tal_system_get_millisecond();
    ui_flush();
    uint32_t t2 = tal_system_get_millisecond();
    /* Logged from framework_tick, not here: the render call chain already uses
     * several KB of the app stack and printf on top of it overflowed 6 KB. */
    s_dbg_draw_ms  = t1 - t0;
    s_dbg_flush_ms = t2 - t1;
    s_dbg_renders++;

    /* Repaint once after a floating panel expires so it disappears. */
    s_toast_was  = ui_toast_active(now_ms);
    s_bubble_was = voice_bubble_active(now_ms);
}

static void anim_schedule(uint32_t now)
{
    uint32_t iv = 0;
    if (overlay_animating(now) || (s_wipe_ms != 0 && since(now, s_wipe_ms) < WIPE_MS + 80U)) {
        iv = 35U;
    } else if (s_cur < 0 && since(now, s_ring_ms) < RING_MS + 40U) {
        iv = 35U;
    } else if (s_cur < 0 && (now % MICRO_PERIOD) < MICRO_MS + 20U) {
        iv = 40U; /* selected icon hop */
    } else if ((s_cur < 0 && since(now, s_ring_ms) < RING_BREATH_MS) || voice_ptt_active() ||
               ui_toast_animating(now)) {
        iv = 60U;
    }
    if (iv != 0 && (int32_t)(now - s_anim_next) >= 0) {
        s_anim_next = now + iv;
        ui_invalidate();
    }
}

void framework_tick(uint32_t now_ms)
{
    int req = s_req_app;
    if (req >= 0) {
        s_req_app = -1;
        if (overlay_active()) {
            overlay_close();
        }
        if (req != s_cur) {
            framework_enter_app(req);
        }
    }

    if (s_cur >= 0 && s_apps[s_cur]->tick != NULL) {
        s_apps[s_cur]->tick(now_ms);
    }
    clock_alarm_tick(now_ms);

    voice_events_t ev;
    if (voice_poll(&ev, &s_voice_seen)) {
        if (s_cur >= 0) {
            mini_app_t *app = (mini_app_t *)s_apps[s_cur];
            if (ev.asr[0] != '\0' && app->voice_text != NULL) {
                app->voice_text(ev.asr);
            }
            if ((ev.reply[0] != '\0' || ev.reply_done) && app->voice_reply != NULL) {
                app->voice_reply(ev.reply, ev.reply_done);
            }
        }
        ui_invalidate();
    }

    bool toast_now  = ui_toast_active(now_ms);
    bool bubble_now = voice_bubble_active(now_ms);
    if ((s_toast_was && !toast_now) || (s_bubble_was && !bubble_now)) {
        ui_invalidate();
    }

    led_fx_tick(now_ms);
    anim_schedule(now_ms);

    if (ui_dirty()) {
        uint32_t r_before = s_dbg_renders;
        render(now_ms);
        if (s_dbg_renders != r_before) {
            PR_NOTICE("dbg: render cur %d draw %ums flush %ums gen %u", s_cur,
                      (unsigned)s_dbg_draw_ms, (unsigned)s_dbg_flush_ms,
                      (unsigned)ak_statuslcd_frame_gen());
        }
    }
}
