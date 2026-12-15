/**
 * @file spinner_app.c
 * @brief Decision wheel Mini App — "what's for dinner?" with 8 food sectors,
 *        an eased needle spin and LED/sfx feedback.
 */

#include <stdio.h>
#include <string.h>

#include "ak_leds.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#define WHEEL_R  78
#define WX       160
#define WY       104
#define SPIN_MS  1800U

static const char *const s_food[8] = {"披萨", "寿司", "火锅", "汉堡",
                                      "拉面", "烧烤", "沙拉", "家常菜"};

/* sin(i * 5.625 deg) * 1000, 65 entries so the wrap at 64 is explicit. */
static const int16_t SIN64[65] = {
    0,    98,   195,  290,  383,  471,  556,  634,  707,  773,  831,  882,  924,
    957,  981,  995,  1000, 995,  981,  957,  924,  882,  831,  773,  707,  634,
    556,  471,  383,  290,  195,  98,   0,    -98,  -195, -290, -383, -471, -556,
    -634, -707, -773, -831, -882, -924, -957, -981, -995, -1000, -995, -981, -957,
    -924, -882, -831, -773, -707, -634, -556, -471, -383, -290, -195, -98,  0,
};

static bool     s_spin;
static uint32_t s_t0;
static uint32_t s_tnext;
static int32_t  s_from;
static int32_t  s_angle; /* continuous while spinning, mod 64 at rest */
static int32_t  s_travel;
static int      s_result = -1;
static uint32_t s_rng = 0x9E3779B9U;

static uint32_t now_ms(void)
{
    return tal_system_get_millisecond();
}

static uint32_t since(uint32_t now, uint32_t start)
{
    int32_t d = (int32_t)(now - start);
    return d < 0 ? 0U : (uint32_t)d;
}

static uint32_t rng(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static int cos64(int step)
{
    return SIN64[(step + 16) & 63];
}

static uint16_t sector_color(int k)
{
    return (k & 1) ? UI_SEL : UI_ACCENT_DEEP;
}

static int isqrt_i(int v)
{
    int r = 0;
    while ((r + 1) * (r + 1) <= v) {
        r++;
    }
    return r;
}

/* Fill the wheel: boundaries sit on the 22.5/67.5/112.5/157.5 deg rays, so a
 * scanline crosses them at x = +-0.414|dy| and +-2.414|dy|. */
static void fill_wheel(void)
{
    const int rr = WHEEL_R * WHEEL_R;
    for (int dy = -WHEEL_R; dy <= WHEEL_R; dy++) {
        int      xm = isqrt_i(rr - dy * dy);
        int      yy = dy < 0 ? -dy : dy;
        int      b2 = yy * 414 / 1000;
        int      b1 = yy * 2414 / 1000;
        int      y  = WY + dy;
        uint16_t c4 = sector_color(4), c0 = sector_color(0), cm = sector_color(dy > 0 ? 2 : 6),
                 ca = sector_color(dy > 0 ? 3 : 5), cb = sector_color(dy > 0 ? 1 : 7);
        if (b1 > xm) {
            b1 = xm;
        }
        if (b2 > b1) {
            b2 = b1;
        }
        if (dy == 0) {
            if (xm > 0) {
                ui_fill(WX - xm, y, xm, 1, c4);
                ui_fill(WX, y, xm, 1, c0);
            }
            continue;
        }
        if (xm > b1) {
            ui_fill(WX - xm, y, xm - b1, 1, c4);
        }
        if (b1 > b2) {
            ui_fill(WX - b1, y, b1 - b2, 1, ca);
        }
        if (b2 > 0) {
            ui_fill(WX - b2, y, 2 * b2, 1, cm);
        }
        if (b1 > b2) {
            ui_fill(WX + b2, y, b1 - b2, 1, cb);
        }
        if (xm > b1) {
            ui_fill(WX + b1, y, xm - b1, 1, c0);
        }
    }
}

static void line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx  = x1 > x0 ? x1 - x0 : x0 - x1;
    int sx  = x0 < x1 ? 1 : -1;
    int dy  = -((y1 > y0) ? (y1 - y0) : (y0 - y1));
    int sy  = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ui_fill(x0, y0, 1, 1, c);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

/* Thick 3px-ish needle; cheap but solid on the 320x240 panel. */
static void needle(int step, uint16_t c)
{
    int ex = WX + cos64(step) * (WHEEL_R - 8) / 1000;
    int ey = WY - SIN64[step & 63] * (WHEEL_R - 8) / 1000;
    line(WX, WY, ex, ey, c);
    line(WX + 1, WY, ex + 1, ey, c);
    line(WX, WY + 1, ex, ey + 1, c);
}

static void draw(void)
{
    ui_title(L("转盘"), L("吃什么？"));

    fill_wheel();

    /* Four spoke lines mark the eight sector boundaries (opposite rays are the
     * same line through the hub). */
    for (int k = 1; k <= 4; k++) {
        int step = (k * 8 - 4) & 63;
        int ex   = WX + cos64(step) * WHEEL_R / 1000;
        int ey   = WY - SIN64[step] * WHEEL_R / 1000;
        line(WX, WY, ex, ey, UI_RULE);
    }
    ui_circle(WX, WY, WHEEL_R + 1, false, UI_ACCENT_DEEP);
    ui_circle(WX, WY, WHEEL_R + 3, false, UI_RULE);

    for (int k = 0; k < 8; k++) {
        int step = k * 8;
        int px   = WX + cos64(step) * 50 / 1000;
        int py   = WY - SIN64[step] * 50 / 1000;
        ui_text_center_box(px - 24, py - 7, 48, 14, L(s_food[k]),
                           (k & 1) ? UI_TEXT : UI_WHITE, sector_color(k));
    }

    needle(s_angle & 63, AK_PAL_RGB(0xF2, 0xC4, 0x6A));
    ui_circle(WX, WY, 7, true, UI_WHITE);
    ui_circle(WX, WY, 3, true, UI_ACCENT_DEEP);

    if (s_spin) {
        ui_text_center_box(0, 186, UI_W, 18, L("转动中…"), UI_DIM, UI_BG);
    } else if (s_result >= 0) {
        char buf[40];
        snprintf(buf, sizeof(buf), L("今晚吃 %s"), L(s_food[s_result]));
        ui_text_center_box(0, 186, UI_W, 18, buf, UI_ACCENT, UI_BG);
    } else {
        ui_text_center_box(0, 186, UI_W, 18, L("按 K1 或编码器开转"), UI_DIM, UI_BG);
    }

    ui_hints(L("K1/按下 转一下"), L("K6说 吃什么"));
}

/* ---- spin --------------------------------------------------------------- */

static void spin_start(void)
{
    if (s_spin) {
        return;
    }
    uint32_t r      = rng();
    int      winner = (int)(r % 8U);
    int      jitter = 3 + (int)((r >> 8) % 3U); /* stay near the sector middle */
    int      target = winner * 8 + jitter;
    int      cur    = s_angle & 63;
    int      delta  = (target - cur + 64) & 63;
    s_from          = s_angle;
    s_travel        = 5 * 64 + delta;
    s_result        = -1;
    s_spin          = true;
    s_t0            = now_ms();
    s_tnext         = s_t0;
    sfx_click();
    ui_invalidate();
}

static void tick(uint32_t now)
{
    if (!s_spin) {
        return;
    }
    uint32_t el = since(now, s_t0);
    if (el >= SPIN_MS) {
        s_angle  = s_from + s_travel;
        s_spin   = false;
        s_result = (s_angle & 63) / 8;
        sfx_win();
        if (ak_leds_available()) {
            for (uint32_t i = 0; i < AK_LEDS_COUNT; i++) {
                ak_leds_set_hue(i, (int32_t)s_result * 3, 42);
            }
            (void)ak_leds_show();
        }
        ui_invalidate();
        return;
    }
    uint32_t t = el * 1000U / SPIN_MS;
    uint32_t e = t * (2000U - t) / 1000U; /* ease-out quad, 0..1000 */
    s_angle    = s_from + (int32_t)((uint32_t)s_travel * e / 1000U);
    if ((int32_t)(now - s_tnext) >= 0) {
        s_tnext = now + 30U;
        ui_invalidate();
    }
}

static void enter(void)
{
    s_rng ^= now_ms() | 1U;
    s_spin   = false;
    s_result = -1;
    s_angle  = 0;
    ui_invalidate();
}

static void leave(void)
{
    if (ak_leds_available()) {
        ak_leds_clear();
        (void)ak_leds_show();
    }
}

static void key(int k, ak_input_event_t ev, uint32_t held)
{
    (void)held;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (k == 1 || k == 4) {
        spin_start();
    }
}

static void encoder_click(void)
{
    spin_start();
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (strstr(text, "吃什么") != NULL || strstr(text, "吃啥") != NULL || strstr(text, "转盘") != NULL) {
        spin_start();
    }
}

const mini_app_t spinner_app = {
    .id            = "spinner",
    .name          = "转盘",
    .hint_l        = "K1/按下 转一下",
    .hint_r        = "K6说 吃什么",
    .enter         = enter,
    .leave         = leave,
    .tick          = tick,
    .draw          = draw,
    .key           = key,
    .encoder       = NULL,
    .encoder_click = encoder_click,
    .voice_text    = voice_text,
    .voice_reply   = NULL,
};
