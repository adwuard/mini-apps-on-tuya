/**
 * @file cat.c
 * @brief Ragdoll cat Mini App — realistic sprite frames + micro-action engine.
 *
 * Six photoreal frames (idle, blink, walk L/R, sleep, talk) are quantised to a
 * 128-colour palette and byte-RLE compressed by tools/catgen. The action engine
 * keeps the cat breathing, blinking, walking, sleeping and reacting to voice.
 */

#include <stdio.h>
#include <string.h>

#include "cat_frames.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "ui.h"

#define CAT_FLOOR_Y 202 /* paws line inside the 320x240 body area */
#define CAT_MIN_X   (CAT_SPRITE_W / 2 + 8)
#define CAT_MAX_X   (UI_W - CAT_SPRITE_W / 2 - 8)
#define CAT_NOSE    AK_PAL_RGB(0xE0, 0x93, 0x93)

static int      s_x        = UI_W / 2;
static int      s_target   = UI_W / 2;
static int      s_move_acc;
static bool     s_sleep;
static uint32_t s_now;
static uint32_t s_last;
static uint32_t s_next_blink;
static uint32_t s_blink_until;
static uint32_t s_talk_until;
static uint32_t s_pet_until;
static uint32_t s_meow_until;
static uint32_t s_rng      = 0x5EED1234u;
static uint32_t s_redraw_ms;
static uint32_t s_next_wander;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

/** Triangle wave in [-amp, amp] with the given period in ms. */
static int tri(uint32_t t, uint32_t period, int amp)
{
    if (period == 0) {
        return 0;
    }
    uint32_t half = period / 2;
    uint32_t p    = t % period;
    if (p < half) {
        return amp - (int)((long)p * 2 * amp / (long)half);
    }
    return -amp + (int)((long)(p - half) * 2 * amp / (long)half);
}

static bool walking(void)
{
    return !s_sleep && s_x != s_target;
}

static bool blinking(void)
{
    return !s_sleep && s_now < s_blink_until;
}

static bool talking(void)
{
    return s_now < s_talk_until;
}

static void heart(int x, int y)
{
    static const uint8_t rows[5] = {0x36, 0x7F, 0x7F, 0x3E, 0x1C};
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 7; c++) {
            if (rows[r] & (0x40 >> c)) {
                ui_fill(x + c, y + r, 1, 1, CAT_NOSE);
            }
        }
    }
}

/** Decode one RLE frame; palette index 0 is white and skipped (the app clears
 *  its body area to white first). */
static void blit_frame(int idx, int x, int y)
{
    if (idx < 0 || idx >= CAT_SPRITE_COUNT) {
        return;
    }
    const cat_frame_t *f  = &cat_sprite_frames[idx];
    const uint8_t     *p  = cat_sprite_rle + f->off;
    int                px = 0;
    int                total = f->w * f->h;
    while (px < total) {
        int run = *p++;
        int ci  = *p++;
        while (run > 0 && px < total) {
            int row  = px / f->w;
            int col  = px - row * f->w;
            int span = f->w - col;
            if (span > run) {
                span = run;
            }
            if (ci != 0) {
                ui_fill(x + col, y + row, span, 1, cat_sprite_palette[ci]);
            }
            px += span;
            run -= span;
        }
    }
}

static void draw_cat(void)
{
    int  bob   = walking() ? tri(s_now, 420, 1) : tri(s_now, s_sleep ? 3600 : 2600, 1);
    int  frame = CAT_FRAME_IDLE;
    if (s_sleep) {
        frame = CAT_FRAME_SLEEP;
    } else if (talking()) {
        frame = CAT_FRAME_TALK;
    } else if (walking()) {
        frame = (s_target > s_x) ? CAT_FRAME_WALK_R : CAT_FRAME_WALK_L;
    } else if (blinking()) {
        frame = CAT_FRAME_BLINK;
    }

    int cell_x = s_x - CAT_SPRITE_W / 2;
    int cell_y = CAT_FLOOR_Y - (CAT_SPRITE_H - 8) + bob;
    blit_frame(frame, cell_x, cell_y);

    if (s_now < s_pet_until) {
        int rise = (int)((s_pet_until - s_now) / 90);
        heart(cell_x + 50, cell_y + 20 - rise);
        heart(cell_x + 128, cell_y + 8 - rise / 2);
    }
    if (s_now < s_meow_until) {
        ui_text_center_box(0, cell_y - 2, UI_W, 16, L("喵~"), UI_WARN, UI_WHITE);
    }
}

static void draw(void)
{
    ui_fill(0, UI_BODY_Y, UI_W, UI_BODY_H, UI_WHITE);

    const char *mood = L("发呆中");
    if (s_sleep) {
        mood = L("睡着了");
    } else if (talking()) {
        mood = L("聊天中");
    } else if (s_now < s_pet_until) {
        mood = L("好舒服");
    } else if (walking()) {
        mood = L("散步中");
    }
    ui_title(L("布偶猫"), mood);

    draw_cat();

    if (s_sleep) {
        int bounce = tri(s_now, 1600, 3);
        ui_text(236, 96 + bounce, "z", UI_DIM, UI_WHITE);
        ui_text(248, 84 + bounce, "z", UI_DIM, UI_WHITE);
        ui_text(262, 72 + bounce, "Z", UI_DIM, UI_WHITE);
    }

    ui_hints(L("K1左 K2右 K4摸 K5睡"), L("K3喵 K6说 长按=菜单"));
}

static void tick(uint32_t now_ms)
{
    uint32_t dt = now_ms - s_last;
    s_last = now_ms;
    s_now  = now_ms;
    if (dt > 200) {
        dt = 200;
    }

    if (s_x != s_target) {
        s_move_acc += (int)(dt * 46);
        int step = s_move_acc / 1000;
        s_move_acc %= 1000;
        if (s_x < s_target) {
            s_x += step;
            if (s_x > s_target) {
                s_x = s_target;
            }
        } else if (s_x > s_target) {
            s_x -= step;
            if (s_x < s_target) {
                s_x = s_target;
            }
        }
    }

    if (s_now >= s_next_blink) {
        s_blink_until = s_now + 140;
        s_next_blink  = s_now + 2200 + rnd() % 2800;
    }

    /* Idle micro-behaviour: wander somewhere new every 9-16 s. Sleeping and
     * being petted / talked to suppress it; after waking the cat waits 6 s. */
    if (s_sleep) {
        s_next_wander = s_now + 6000;
    } else if (s_x == s_target && s_now >= s_pet_until && s_now >= s_talk_until) {
        if (s_next_wander == 0) {
            s_next_wander = s_now + 9000 + rnd() % 7000;
        } else if (s_now >= s_next_wander) {
            int step = (int)(rnd() % 61) - 30;
            if (step > -12 && step < 12) {
                step = step < 0 ? -20 : 20;
            }
            s_target = s_x + step;
            if (s_target < CAT_MIN_X) {
                s_target = CAT_MIN_X;
            }
            if (s_target > CAT_MAX_X) {
                s_target = CAT_MAX_X;
            }
            s_next_wander = s_now + 9000 + rnd() % 7000;
        }
    }

    /* the cat always breathes: repaint at ~10 fps */
    if (s_now - s_redraw_ms >= 100) {
        s_redraw_ms = s_now;
        ui_invalidate();
    }
}

static void pet(void)
{
    s_sleep      = false;
    s_pet_until  = s_now + 1000;
    s_meow_until = s_now + 900;
    sfx_click();
    ui_invalidate();
}

static void meow(void)
{
    s_sleep      = false;
    s_talk_until = s_now + 1200;
    s_meow_until = s_now + 1200;
    sfx_click();
    ui_invalidate();
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    switch (k) {
    case 1:
        s_sleep  = false;
        s_target = s_x > CAT_MIN_X + 26 ? s_x - 26 : s_x;
        ui_invalidate();
        break;
    case 2:
        s_sleep  = false;
        s_target = s_x < CAT_MAX_X - 26 ? s_x + 26 : s_x;
        ui_invalidate();
        break;
    case 3:
        meow();
        break;
    case 4:
        pet();
        break;
    case 5:
        s_sleep = !s_sleep;
        sfx_click();
        ui_invalidate();
        break;
    default:
        break;
    }
}

static void encoder(int32_t detents)
{
    s_sleep = false;
    int dir = detents > 0 ? 1 : -1;
    s_target += dir * 18 * (detents > 0 ? detents : -detents);
    if (s_target < CAT_MIN_X) {
        s_target = CAT_MIN_X;
    }
    if (s_target > CAT_MAX_X) {
        s_target = CAT_MAX_X;
    }
    ui_invalidate();
}

static void encoder_click(void)
{
    pet();
}

static void enter(void)
{
    s_now         = 0;
    s_last        = 0;
    s_next_blink  = 1800;
    s_next_wander = 0;
    s_sleep       = false;
    s_target      = s_x;
    ui_invalidate();
}

static bool says(const char *text, const char *word)
{
    return text != NULL && strstr(text, word) != NULL;
}

/** Voice commands steer the action engine: a few keywords map straight to
 *  walk/sleep/meow/pet so talking to the cat visibly moves it. */
static void voice_text(const char *text)
{
    s_sleep = false;
    if (says(text, "过来") || says(text, "回来") || says(text, "快来")) {
        s_target = UI_W / 2;
    } else if (says(text, "左")) {
        s_target = s_x - 40 >= CAT_MIN_X ? s_x - 40 : CAT_MIN_X;
    } else if (says(text, "右")) {
        s_target = s_x + 40 <= CAT_MAX_X ? s_x + 40 : CAT_MAX_X;
    } else if (says(text, "睡")) {
        s_sleep = true;
    } else if (says(text, "喵") || says(text, "叫一声")) {
        meow();
    } else if (says(text, "摸") || says(text, "乖") || says(text, "可爱")) {
        pet();
    }
    ui_invalidate();
}

static void voice_reply(const char *text, bool done)
{
    if (text != NULL) {
        s_talk_until = s_now + 2600;
        s_meow_until = s_now + 1600;
        ui_invalidate();
    }
    (void)done;
}

const mini_app_t cat_app = {
    .id            = "cat",
    .name          = "布偶猫",
    .hint_l        = "K1左 K2右 K4摸 K5睡",
    .hint_r        = "K3喵 K6说 长按=菜单",
    .enter         = enter,
    .leave         = NULL,
    .tick          = tick,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = voice_text,
    .voice_reply   = voice_reply,
};
