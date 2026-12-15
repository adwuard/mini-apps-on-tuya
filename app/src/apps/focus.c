/**
 * @file focus.c
 * @brief Focus Mini App — pomodoro timer with a segment ring + world clocks.
 */

#include <stdio.h>
#include <string.h>

#include "bigdigits.h"
#include "clockutil.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"

#define FOCUS_WORK_MIN  25
#define FOCUS_BREAK_MIN 5

static bool     s_is_break;
static bool     s_running;
static int      s_work_min  = FOCUS_WORK_MIN;
static int      s_break_min = FOCUS_BREAK_MIN;
static uint32_t s_end_ms;
static uint32_t s_left_ms;
static int      s_rounds;
static int      s_last_sec = -1;
static bool     s_init;

static uint32_t duration_ms(void)
{
    return (uint32_t)(s_is_break ? s_break_min : s_work_min) * 60000U;
}

static uint32_t left_now(uint32_t now_ms)
{
    if (!s_running) {
        return s_left_ms;
    }
    int32_t left = (int32_t)(s_end_ms - now_ms);
    return left > 0 ? (uint32_t)left : 0U;
}

static void reset_timer(void)
{
    s_running = false;
    s_left_ms = duration_ms();
    s_last_sec = -1;
    ui_invalidate();
}

static void start_pause(uint32_t now_ms)
{
    if (s_running) {
        s_left_ms = left_now(now_ms);
        s_running = false;
    } else {
        if (s_left_ms == 0) {
            s_left_ms = duration_ms();
        }
        s_end_ms  = now_ms + s_left_ms;
        s_running = true;
    }
    sfx_click();
    ui_invalidate();
}

static void switch_mode(void)
{
    s_is_break = !s_is_break;
    reset_timer();
}

static void adjust(int delta)
{
    if (s_running) {
        return;
    }
    if (s_is_break) {
        s_break_min += delta;
        if (s_break_min < 1) {
            s_break_min = 1;
        }
        if (s_break_min > 30) {
            s_break_min = 30;
        }
    } else {
        s_work_min += delta;
        if (s_work_min < 5) {
            s_work_min = 5;
        }
        if (s_work_min > 60) {
            s_work_min = 60;
        }
    }
    reset_timer();
}

/* 72 dots around the dial (5 degrees apart, radius 66). */
static const int16_t s_ring[72][2] = {
    {66, 0}, {66, 6}, {65, 11}, {64, 17}, {62, 23}, {60, 28}, {57, 33}, {54, 38}, {51, 42},
    {47, 47}, {42, 51}, {38, 54}, {33, 57}, {28, 60}, {23, 62}, {17, 64}, {11, 65}, {6, 66},
    {0, 66}, {-6, 66}, {-11, 65}, {-17, 64}, {-23, 62}, {-28, 60}, {-33, 57}, {-38, 54}, {-42, 51},
    {-47, 47}, {-51, 42}, {-54, 38}, {-57, 33}, {-60, 28}, {-62, 23}, {-64, 17}, {-65, 11}, {-66, 6},
    {-66, 0}, {-66, -6}, {-65, -11}, {-64, -17}, {-62, -23}, {-60, -28}, {-57, -33}, {-54, -38}, {-51, -42},
    {-47, -47}, {-42, -51}, {-38, -54}, {-33, -57}, {-28, -60}, {-23, -62}, {-17, -64}, {-11, -65}, {-6, -66},
    {0, -66}, {6, -66}, {11, -65}, {17, -64}, {23, -62}, {28, -60}, {33, -57}, {38, -54}, {42, -51},
    {47, -47}, {51, -42}, {54, -38}, {57, -33}, {60, -28}, {62, -23}, {64, -17}, {65, -11}, {66, -6},
};

static void draw_clock_row(int y, const char *city, int offset_h)
{
    int yy, mm, dd, wd, hh, mi;
    clock_now(&yy, &mm, &dd, &wd, &hh, &mi);
    int t = ((hh + offset_h) % 24 + 24) % 24;
    char buf[16];
    snprintf(buf, sizeof(buf), "%02d:%02d", t, mi);
    ui_text_box(196, y, 56, 18, L(city), UI_DIM, UI_BG);
    ui_text_box(252, y, 56, 18, buf, UI_TEXT, UI_BG);
}

static void draw(void)
{
    uint32_t now   = tal_system_get_millisecond();
    uint32_t left  = left_now(now);
    uint32_t total = duration_ms();
    uint32_t sec   = (left + 999U) / 1000U;

    ui_title(L("专注"),
             s_running ? (s_is_break ? L("休息中") : L("专注中"))
                       : (s_is_break ? L("休息") : L("番茄钟")));

    const int cx = 96, cy = 118;
    uint32_t done = total > left ? (total - left) * 72U / total : 0U;
    uint16_t ring = s_is_break ? UI_OK : UI_ACCENT;
    for (int i = 0; i < 72; i++) {
        uint16_t c = (uint32_t)i < done ? ring : UI_RULE;
        ui_fill(cx + s_ring[i][0] - 1, cy + s_ring[i][1] - 1, 3, 3, c);
    }

    char buf[16];
    snprintf(buf, sizeof(buf), "%02u:%02u", sec / 60U, sec % 60U);
    int dw = bigdigits_width(buf, 20, 4);
    bigdigits_draw(cx - dw / 2, cy - 20, buf, 20, 40, 4, s_is_break ? UI_OK : UI_WHITE);

    snprintf(buf, sizeof(buf), L("%s %d分"), s_is_break ? L("休息") : L("专注"),
             s_is_break ? s_break_min : s_work_min);
    ui_text_center_box(0, 172, 192, 18, buf, UI_DIM, UI_BG);

    char rounds[32];
    snprintf(rounds, sizeof(rounds), L("已完成 %d 轮"), s_rounds);
    ui_text_box(196, 32, 116, 18, L("世界时钟"), UI_ACCENT, UI_BG);
    ui_text_box(196, 204, 116, 16, rounds, UI_DIM, UI_BG);
    draw_clock_row(56, "东京", 1);
    draw_clock_row(80, "悉尼", 3);
    draw_clock_row(104, "伦敦", -8);
    draw_clock_row(128, "纽约", -13);

    ui_hints(L("K1开始 K2重置 K3切换"), L("旋转调时长"));
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    uint32_t now = tal_system_get_millisecond();
    if (ev == AK_INPUT_EVENT_UP) {
        if (k == 1) {
            start_pause(now);
        } else if (k == 2) {
            reset_timer();
        } else if (k == 3) {
            switch_mode();
        }
    }
}

static void encoder(int32_t detents)
{
    adjust(detents);
}

static void encoder_click(void)
{
    start_pause(tal_system_get_millisecond());
}

static void tick(uint32_t now_ms)
{
    if (!s_running) {
        return;
    }
    uint32_t left = left_now(now_ms);
    if (left == 0) {
        s_running = false;
        if (s_is_break) {
            s_is_break = false;
        } else {
            s_rounds++;
            s_is_break = true;
        }
        s_left_ms = duration_ms();
        s_last_sec = -1;
        sfx_win();
        ui_invalidate();
        return;
    }
    int sec = (int)((left + 999U) / 1000U);
    if (sec != s_last_sec) {
        s_last_sec = sec;
        ui_invalidate();
    }
}

static void enter(void)
{
    if (!s_init) {
        s_init = true;
        reset_timer();
        return;
    }
    ui_invalidate();
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (strstr(text, "暂停") != NULL) {
        if (s_running) {
            start_pause(tal_system_get_millisecond());
        }
    } else if (strstr(text, "开始") != NULL || strstr(text, "继续") != NULL) {
        if (!s_running) {
            start_pause(tal_system_get_millisecond());
        }
    } else if (strstr(text, "重置") != NULL) {
        reset_timer();
    } else if (strstr(text, "休息") != NULL) {
        if (!s_is_break) {
            switch_mode();
        }
    }
}

const mini_app_t focus_app = {
    .id            = "focus",
    .name          = "专注",
    .hint_l        = "K1开始 K2重置 K3切换",
    .hint_r        = "旋转调时长",
    .enter         = enter,
    .leave         = NULL,
    .tick          = tick,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = voice_text,
    .voice_reply   = NULL,
};
