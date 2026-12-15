/**
 * @file snake.c
 * @brief Snake mini game — 16x12 grid, keys + voice steering, LED bite flash.
 */

#include <stdio.h>
#include <string.h>

#include "ak_kv.h"
#include "ak_leds.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"

#define S_COLS 16
#define S_ROWS 12
#define S_CELL 16
#define S_OX   32
#define S_OY   28
#define S_MAX  (S_COLS * S_ROWS)
#define HI_KEY "ma.snake.hi"

enum { SN_READY = 0, SN_RUN, SN_PAUSE, SN_DEAD };

static const int DX[4] = {0, 1, 0, -1};
static const int DY[4] = {-1, 0, 1, 0}; /* 0=up 1=right 2=down 3=left */

static uint8_t  s_state;
static int16_t  s_x[S_MAX];
static int16_t  s_y[S_MAX];
static int      s_head;
static int      s_len;
static int      s_dir;
static int      s_next_dir;
static int      s_fx = 8, s_fy = 6;
static int      s_score;
static int      s_best;
static uint32_t s_interval;
static uint32_t s_last_step;
static uint32_t s_led_until;
static uint32_t s_rng = 0xC0FFEE11u;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

static void best_load(void)
{
    uint8_t *buf = NULL;
    size_t   len = 0;
    if (ak_kv_get(HI_KEY, &buf, &len) == OPRT_OK && buf != NULL) {
        if (len == sizeof(uint16_t)) {
            uint16_t v;
            memcpy(&v, buf, sizeof(v));
            s_best = v;
        }
        ak_kv_free(buf);
    }
}

static void best_save(void)
{
    uint16_t v = (uint16_t)s_best;
    (void)ak_kv_set(HI_KEY, (const uint8_t *)&v, sizeof(v));
}

static void spawn_food(void)
{
    for (int tries = 0; tries < 500; tries++) {
        int fx = (int)(rnd() % S_COLS);
        int fy = (int)(rnd() % S_ROWS);
        bool hit = false;
        for (int k = 0; k < s_len; k++) {
            int idx = (s_head + S_MAX - k) % S_MAX;
            if (s_x[idx] == fx && s_y[idx] == fy) {
                hit = true;
                break;
            }
        }
        if (!hit) {
            s_fx = fx;
            s_fy = fy;
            return;
        }
    }
}

static void start_game(void)
{
    s_len  = 3;
    s_head = 2;
    s_x[0] = 2;
    s_y[0] = 6;
    s_x[1] = 3;
    s_y[1] = 6;
    s_x[2] = 4;
    s_y[2] = 6;
    s_dir      = 1; /* right */
    s_next_dir = 1;
    s_score    = 0;
    s_interval = 220;
    s_last_step = tal_system_get_millisecond();
    spawn_food();
    s_state = SN_RUN;
    sfx_click();
    ui_invalidate();
}

static void die(void)
{
    s_state = SN_DEAD;
    if (s_score > s_best) {
        s_best = s_score;
        best_save();
    }
    sfx_over();
    ui_invalidate();
}

static void step_game(void)
{
    s_dir = s_next_dir;
    int hx = s_x[s_head] + DX[s_dir];
    int hy = s_y[s_head] + DY[s_dir];
    if (hx < 0 || hx >= S_COLS || hy < 0 || hy >= S_ROWS) {
        die();
        return;
    }
    bool eat = (hx == s_fx && hy == s_fy);
    int  n   = eat ? s_len : s_len - 1;
    for (int k = 0; k < n; k++) {
        int idx = (s_head + S_MAX - k) % S_MAX;
        if (s_x[idx] == hx && s_y[idx] == hy) {
            die();
            return;
        }
    }
    s_head = (s_head + 1) % S_MAX;
    s_x[s_head] = (int16_t)hx;
    s_y[s_head] = (int16_t)hy;
    if (eat) {
        s_len++;
        s_score += 10;
        if (s_score > s_best) {
            s_best = s_score;
        }
        spawn_food();
        s_interval = s_score < 130 ? 220U - (uint32_t)s_score : 90U;
        sfx_merge();
        if (ak_leds_available()) {
            ak_leds_set_hue((uint32_t)((s_score / 10) % AK_LEDS_COUNT), s_score % 24, 48);
            (void)ak_leds_show();
            s_led_until = tal_system_get_millisecond() + 120U;
        }
    }
    ui_invalidate();
}

static void set_dir(int d)
{
    if (s_state == SN_READY || s_state == SN_DEAD) {
        start_game();
        return;
    }
    if (s_state != SN_RUN) {
        return;
    }
    if ((d + 2) % 4 == s_dir) {
        return; /* no instant reversal */
    }
    s_next_dir = d;
}

static void draw_cell(int cx, int cy, uint16_t color)
{
    ui_fill(S_OX + cx * S_CELL + 1, S_OY + cy * S_CELL + 1, S_CELL - 2, S_CELL - 2, color);
}

static void draw(void)
{
    char line[48];
    snprintf(line, sizeof(line), L("分数 %d  最高 %d"), s_score, s_best);
    ui_title(L("贪吃蛇"), line);

    ui_fill(S_OX - 2, S_OY - 2, S_COLS * S_CELL + 4, S_ROWS * S_CELL + 4, UI_PANEL);
    ui_frame(S_OX - 2, S_OY - 2, S_COLS * S_CELL + 4, S_ROWS * S_CELL + 4, UI_RULE);

    ui_circle(S_OX + s_fx * S_CELL + S_CELL / 2, S_OY + s_fy * S_CELL + S_CELL / 2, 5, true, UI_WARN);

    for (int k = s_len - 1; k >= 0; k--) {
        int     idx = (s_head + S_MAX - k) % S_MAX;
        uint16_t c  = (k == 0) ? UI_ACCENT
                               : ((k % 2) ? AK_PAL_RGB(0x3E, 0x8E, 0x3E) : AK_PAL_RGB(0x2E, 0x6B, 0x2E));
        draw_cell(s_x[idx], s_y[idx], c);
    }

    if (s_state == SN_READY) {
        const int w = 210, h = 70, x = (UI_W - w) / 2, y = 96;
        ui_dialog(x, y, w, h, L("贪吃蛇"));
        ui_text_center_box(x, y + 24, w, 18, L("按方向键开始"), UI_WHITE, UI_PANEL);
        ui_text_center_box(x, y + 44, w, 16, L("K1左 K2上 K3右 K5下"), UI_DIM, UI_PANEL);
    } else if (s_state == SN_PAUSE) {
        const int w = 180, h = 48, x = (UI_W - w) / 2, y = 110;
        ui_dialog(x, y, w, h, L("暂停"));
        ui_text_center_box(x, y + 24, w, 18, L("K4 继续"), UI_DIM, UI_PANEL);
    } else if (s_state == SN_DEAD) {
        const int w = 230, h = 76, x = (UI_W - w) / 2, y = 96;
        snprintf(line, sizeof(line), L("游戏结束  得分 %d"), s_score);
        ui_dialog(x, y, w, h, L("撞到了"));
        ui_text_center_box(x, y + 26, w, 18, line, UI_WARN, UI_PANEL);
        ui_text_center_box(x, y + 46, w, 16, L("按方向键重来"), UI_DIM, UI_PANEL);
    }

    ui_hints(L("K1左 K2上 K3右 K5下 K4暂停"), L("K6说方向"));
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    switch (k) {
    case 1:
        set_dir(3);
        break;
    case 2:
        set_dir(0);
        break;
    case 3:
        set_dir(1);
        break;
    case 4:
        if (s_state == SN_RUN) {
            s_state = SN_PAUSE;
        } else if (s_state == SN_PAUSE) {
            s_state = SN_RUN;
            s_last_step = tal_system_get_millisecond();
        }
        ui_invalidate();
        break;
    case 5:
        set_dir(2);
        break;
    default:
        break;
    }
}

static void encoder(int32_t detents)
{
    if (detents == 0) {
        return;
    }
    if (s_state == SN_RUN) {
        set_dir(((s_dir + (detents > 0 ? 1 : 3)) % 4));
    }
}

static void encoder_click(void)
{
    if (s_state == SN_READY || s_state == SN_DEAD) {
        start_game();
    } else if (s_state == SN_RUN) {
        s_state = SN_PAUSE;
        ui_invalidate();
    } else if (s_state == SN_PAUSE) {
        s_state = SN_RUN;
        s_last_step = tal_system_get_millisecond();
        ui_invalidate();
    }
}

static void tick(uint32_t now_ms)
{
    if (s_led_until != 0U && (int32_t)(now_ms - s_led_until) >= 0) {
        s_led_until = 0U;
        ak_leds_clear();
        (void)ak_leds_show();
    }
    if (s_state == SN_RUN && (int32_t)(now_ms - s_last_step) >= (int32_t)s_interval) {
        s_last_step = now_ms;
        step_game();
    }
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (strstr(text, "上") != NULL) {
        set_dir(0);
    } else if (strstr(text, "下") != NULL) {
        set_dir(2);
    } else if (strstr(text, "左") != NULL) {
        set_dir(3);
    } else if (strstr(text, "右") != NULL) {
        set_dir(1);
    } else if (strstr(text, "暂停") != NULL && s_state == SN_RUN) {
        s_state = SN_PAUSE;
        ui_invalidate();
    } else if ((strstr(text, "开始") != NULL || strstr(text, "继续") != NULL) && s_state != SN_RUN) {
        if (s_state == SN_READY || s_state == SN_DEAD) {
            start_game();
        } else {
            s_state = SN_RUN;
            s_last_step = tal_system_get_millisecond();
            ui_invalidate();
        }
    }
}

static void enter(void)
{
    best_load();
    if (s_state == SN_RUN) {
        s_state = SN_PAUSE;
    }
    ui_invalidate();
}

static void leave(void)
{
    if (s_state == SN_RUN) {
        s_state = SN_PAUSE;
    }
    ak_leds_clear();
    (void)ak_leds_show();
}

const mini_app_t snake_app = {
    .id            = "snake",
    .name          = "贪吃蛇",
    .hint_l        = "K1左 K2上 K3右 K5下 K4暂停",
    .hint_r        = "K6说方向",
    .enter         = enter,
    .leave         = leave,
    .tick          = tick,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = voice_text,
    .voice_reply   = NULL,
};
