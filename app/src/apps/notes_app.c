/**
 * @file notes_app.c
 * @brief Voice-note Mini App — a stack of cards, newest on top, with a sliding
 *        reveal when browsing and a manual CJK/ASCII line wrap.
 *
 * Notes are created by voice ("记一下买牛奶"), by the note_* MCP tools, or
 * deleted here; the store is shared with the AI thread, so the list reloads
 * whenever note_gen() moves.
 */

#include <stdio.h>
#include <string.h>

#include "i18n.h"
#include "mini_app.h"
#include "note_store.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#define CARD_X 16
#define CARD_Y 26
#define CARD_W 288
#define CARD_H 160
#define CARD_LINES 7
#define SLIDE_MS 150U

static note_rec_t s_list[NOTE_MAX];
static int        s_n;
static int        s_idx;
static uint32_t   s_seen;
static bool       s_anim;
static int        s_anim_dir; /* +1 older slides in from the right, -1 push out */
static int        s_idx_old;
static uint32_t   s_anim_t0;
static uint32_t   s_anim_next;
static bool       s_init;

static uint32_t now_ms(void)
{
    return tal_system_get_millisecond();
}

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

static void reload(void)
{
    s_n       = note_list(s_list, NOTE_MAX);
    s_seen    = note_gen();
    if (s_idx >= s_n) {
        s_idx = s_n > 0 ? s_n - 1 : 0;
    }
}

static void start_anim(int dir, int old_idx)
{
    s_anim      = true;
    s_anim_dir  = dir;
    s_idx_old   = old_idx;
    s_anim_t0   = now_ms();
    s_anim_next = s_anim_t0;
}

/* ---- text wrap ---------------------------------------------------------- */

/** Greedy wrap at 6 px per ASCII byte / 12 px per CJK char; prefers spaces. */
static int wrap_lines(const char *text, char lines[][64], int max_lines, int max_w)
{
    int         nl = 0;
    const char *p  = text;
    while (*p != '\0' && nl < max_lines) {
        int         w          = 0;
        const char *line_start = p;
        const char *cut        = p;
        const char *last_space = NULL;
        const char *q          = p;
        while (*q != '\0') {
            unsigned char c   = (unsigned char)*q;
            int           cw  = (c < 0x80) ? 6 : 12;
            int           seq = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2 : ((c & 0xF0) == 0xE0) ? 3 : 4;
            if (w + cw > max_w) {
                break;
            }
            if (c == ' ') {
                last_space = q;
            }
            w += cw;
            q += seq;
            cut = q;
        }
        if (*q != '\0' && last_space != NULL && last_space > line_start + 6) {
            cut = last_space; /* break at the space, skip it on the next line */
        }
        size_t len = (size_t)(cut - line_start);
        if (len > 63) {
            len = 63;
        }
        memcpy(lines[nl], line_start, len);
        lines[nl][len] = '\0';
        nl++;
        p = cut;
        while (*p == ' ') {
            p++;
        }
        if (cut == line_start) { /* safety: always make progress */
            p = line_start + 1;
        }
    }
    return nl;
}

/* ---- drawing ------------------------------------------------------------ */

static void draw_card(const note_rec_t *r, int num, int total, int x)
{
    ui_fill(x + 9, CARD_Y + 10, CARD_W, CARD_H, UI_DEEP); /* two shadow layers */
    ui_fill(x + 5, CARD_Y + 5, CARD_W, CARD_H, UI_DEEP);
    ui_fill(x, CARD_Y, CARD_W, CARD_H, UI_PANEL);
    ui_frame(x, CARD_Y, CARD_W, CARD_H, UI_RULE);
    ui_fill(x + 1, CARD_Y + 1, CARD_W - 2, 2, UI_ACCENT_DEEP);

    char stamp[32];
    if (r->y > 0) {
        snprintf(stamp, sizeof(stamp), "%02u-%02u %02u:%02u", r->m, r->d, r->hh, r->mi);
    } else {
        snprintf(stamp, sizeof(stamp), "--");
    }
    ui_text_box(x + 12, CARD_Y + 8, CARD_W - 90, 16, stamp, UI_ACCENT, UI_PANEL);

    char page[16];
    snprintf(page, sizeof(page), "%d/%d", num, total);
    ui_text_box(x + CARD_W - 72, CARD_Y + 8, 60, 16, page, UI_DIM, UI_PANEL);
    ui_hline(x + 10, CARD_Y + 26, CARD_W - 20, UI_RULE);

    static char lines[CARD_LINES][64];
    int         n = wrap_lines(r->text, lines, CARD_LINES, CARD_W - 24);
    for (int i = 0; i < n; i++) {
        ui_text_box(x + 12, CARD_Y + 32 + i * 17, CARD_W - 24, 16, lines[i], UI_TEXT, UI_PANEL);
    }
}

static void draw_dots(int total, int cur)
{
    if (total <= 0) {
        return;
    }
    int span = total * 10 - 4;
    int x0   = (UI_W - span) / 2;
    for (int i = 0; i < total && i < NOTE_MAX; i++) {
        ui_fill(x0 + i * 10, 200, 6, 6, i == cur ? UI_ACCENT : UI_RULE);
    }
}

static void draw(void)
{
    if (s_n == 0) {
        ui_title(L("便签"), "0");
        ui_text_center_box(0, 90, UI_W, 20, L("还没有便签"), UI_DIM, UI_BG);
        ui_text_center_box(0, 116, UI_W, 20, L("长按K6说 记一下买牛奶"), UI_ACCENT, UI_BG);
        ui_hints(L("长按K6语音记便签"), L("长按编码器=菜单"));
        return;
    }

    char right[16];
    snprintf(right, sizeof(right), "%d 张", s_n);
    ui_title(L("便签"), right);

    if (s_anim) {
        uint32_t el = since(now_ms(), s_anim_t0);
        int      e  = ease_out(el, SLIDE_MS);
        int      off = CARD_W - CARD_W * e / 1000;
        if (s_anim_dir < 0) {
            draw_card(&s_list[s_idx], s_idx + 1, s_n, CARD_X);
            draw_card(&s_list[s_idx_old], s_idx_old + 1, s_n, CARD_X + CARD_W - off);
        } else {
            draw_card(&s_list[s_idx_old], s_idx_old + 1, s_n, CARD_X);
            draw_card(&s_list[s_idx], s_idx + 1, s_n, CARD_X + off);
        }
    } else {
        draw_card(&s_list[s_idx], s_idx + 1, s_n, CARD_X);
    }

    draw_dots(s_n, s_idx);
    ui_hints(L("旋转翻页 按下下一张"), L("K1最新 K4删除"));
}

/* ---- input -------------------------------------------------------------- */

static void go(int dir)
{
    if (s_n <= 1 || s_anim) {
        return;
    }
    int next = s_idx + dir;
    if (next < 0) {
        next = s_n - 1;
    }
    if (next >= s_n) {
        next = 0;
    }
    s_idx_old = s_idx;
    s_idx     = next;
    start_anim(dir > 0 ? 1 : -1, s_idx_old);
    sfx_move();
    ui_invalidate();
}

static void delete_current(void)
{
    if (s_n == 0) {
        return;
    }
    note_delete(s_list[s_idx].id);
    reload();
    sfx_over();
    ui_toast(L("已删除"), now_ms());
    ui_invalidate();
}

static void jump_newest(void)
{
    if (s_n == 0 || s_idx == 0) {
        return;
    }
    s_idx_old = s_idx;
    s_idx     = 0;
    start_anim(-1, s_idx_old);
    ui_invalidate();
}

static void key(int k, ak_input_event_t ev, uint32_t held)
{
    (void)held;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (k == 4) {
        delete_current();
    } else if (k == 1) {
        jump_newest();
    }
}

static void encoder(int32_t detents)
{
    if (detents == 0) {
        return;
    }
    int dir = detents > 0 ? 1 : -1;
    for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
        go(dir);
    }
}

static void encoder_click(void)
{
    go(1);
}

static void tick(uint32_t now)
{
    if (note_gen() != s_seen) {
        reload();
        ui_invalidate();
    }
    if (s_anim) {
        if (since(now, s_anim_t0) >= SLIDE_MS + 20U) {
            s_anim = false;
            ui_invalidate();
        } else if ((int32_t)(now - s_anim_next) >= 0) {
            s_anim_next = now + 30U;
            ui_invalidate();
        }
    }
}

static void enter(void)
{
    if (!s_init) {
        s_init = true;
        s_idx  = 0;
    }
    s_anim = false;
    reload();
    ui_invalidate();
}

static void voice_text(const char *text)
{
    if (text == NULL || text[0] == '\0') {
        return;
    }
    const char *body = text;
    static const char *const keys[] = {"记一下", "记一笔", "记录", "便签", "备忘"};
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        const char *p = strstr(text, keys[i]);
        if (p != NULL) {
            p += strlen(keys[i]);
            for (;;) {
                if (*p == ' ' || *p == ',' || *p == ':') {
                    p++;
                } else if ((unsigned char)p[0] == 0xEF && (unsigned char)p[1] == 0xBC &&
                           ((unsigned char)p[2] == 0x8C || (unsigned char)p[2] == 0x9A)) {
                    p += 3; /* fullwidth comma / colon */
                } else {
                    break;
                }
            }
            if (*p != '\0') {
                body = p;
            } else {
                return; /* keyword only, nothing to store */
            }
            break;
        }
    }
    if (note_add(body) >= 0) {
        s_anim = false;
        s_idx  = 0;
        reload();
        sfx_merge();
        ui_toast(L("已记下"), now_ms());
        ui_invalidate();
    } else {
        ui_toast(L("便签已满"), now_ms());
    }
}

const mini_app_t notes_app = {
    .id            = "notes",
    .name          = "便签",
    .hint_l        = "旋转翻页 按下下一张",
    .hint_r        = "K1最新 K4删除",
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
