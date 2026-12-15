/**
 * @file game2048.c
 * @brief 2048 Mini App — 6 keys: K1← K2↑ K3→ K5↓, K4 undo, K6 new.
 */

#include <stdio.h>
#include <string.h>

#include "ak_kv.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"

#define BEST_KEY "ma.2048.best"

static uint16_t s_board[4][4];
static uint32_t s_score;
static uint32_t s_best;
static uint8_t  s_state; /* 0 play, 1 won banner shown, 2 over */

static uint16_t s_undo_board[4][4];
static uint32_t s_undo_score;
static bool     s_undo_ok;

static uint32_t s_rng = 0x12345678U;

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
    if (ak_kv_get(BEST_KEY, &buf, &len) == OPRT_OK && buf != NULL && len == 4) {
        memcpy(&s_best, buf, 4);
    }
    if (buf != NULL) {
        ak_kv_free(buf);
    }
}

static void best_save(void)
{
    (void)ak_kv_set(BEST_KEY, (const uint8_t *)&s_best, 4);
}

static void spawn(void)
{
    int empty[16][2];
    int n = 0;
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (s_board[r][c] == 0) {
                empty[n][0] = r;
                empty[n][1] = c;
                n++;
            }
        }
    }
    if (n == 0) {
        return;
    }
    int idx = (int)(rnd() % (uint32_t)n);
    s_board[empty[idx][0]][empty[idx][1]] = (rnd() % 10U == 0) ? 4 : 2;
}

static void new_game(void)
{
    memset(s_board, 0, sizeof(s_board));
    s_score   = 0;
    s_state   = 0;
    s_undo_ok = false;
    spawn();
    spawn();
    ui_invalidate();
}

static int slide_line(uint16_t line[4], uint16_t out[4])
{
    int      vals[4];
    int      n = 0;
    int      gained = 0;
    for (int i = 0; i < 4; i++) {
        if (line[i] != 0) {
            vals[n++] = line[i];
        }
    }
    int m = 0;
    for (int i = 0; i < n; i++) {
        if (i + 1 < n && vals[i] == vals[i + 1]) {
            uint16_t v = (uint16_t)(vals[i] * 2);
            out[m++]   = v;
            gained += v;
            if (v == 2048) {
                s_state = s_state == 2 ? 2 : 1;
            }
            i++;
        } else {
            out[m++] = (uint16_t)vals[i];
        }
    }
    while (m < 4) {
        out[m++] = 0;
    }
    int changed = 0;
    for (int i = 0; i < 4; i++) {
        if (line[i] != out[i]) {
            changed = 1;
        }
    }
    return changed ? (gained > 0 ? 2 : 1) : 0;
}

static bool can_move(void)
{
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            if (s_board[r][c] == 0) {
                return true;
            }
            if (c + 1 < 4 && s_board[r][c] == s_board[r][c + 1]) {
                return true;
            }
            if (r + 1 < 4 && s_board[r][c] == s_board[r + 1][c]) {
                return true;
            }
        }
    }
    return false;
}

static void move(int dir) /* 0 left, 1 up, 2 right, 3 down */
{
    if (s_state == 2) {
        return;
    }
    memcpy(s_undo_board, s_board, sizeof(s_board));
    s_undo_score = s_score;

    int moved = 0, merged = 0;
    for (int i = 0; i < 4; i++) {
        uint16_t line[4], out[4];
        for (int j = 0; j < 4; j++) {
            switch (dir) {
            case 0:
                line[j] = s_board[i][j];
                break;
            case 2:
                line[j] = s_board[i][3 - j];
                break;
            case 1:
                line[j] = s_board[j][i];
                break;
            default:
                line[j] = s_board[3 - j][i];
                break;
            }
        }
        int res = slide_line(line, out);
        if (res == 1) {
            moved = 1;
        } else if (res == 2) {
            moved  = 1;
            merged = 1;
        }
        for (int j = 0; j < 4; j++) {
            switch (dir) {
            case 0:
                s_board[i][j] = out[j];
                break;
            case 2:
                s_board[i][3 - j] = out[j];
                break;
            case 1:
                s_board[j][i] = out[j];
                break;
            default:
                s_board[3 - j][i] = out[j];
                break;
            }
        }
    }

    if (!moved) {
        return;
    }
    s_undo_ok = true;
    spawn();
    if (merged) {
        sfx_merge();
    } else {
        sfx_move();
    }
    if (s_score > s_best) {
        s_best = s_score;
        best_save();
    }
    if (!can_move() && s_state != 1) {
        s_state = 2;
        sfx_over();
    }
    ui_invalidate();
}

static void undo(void)
{
    if (!s_undo_ok) {
        return;
    }
    memcpy(s_board, s_undo_board, sizeof(s_board));
    s_score   = s_undo_score;
    s_undo_ok = false;
    s_state   = 0;
    ui_invalidate();
}

/* ---- drawing ----------------------------------------------------------- */

static uint16_t tile_color(uint16_t v)
{
    switch (v) {
    case 2:
        return AK_PAL_RGB(0xEE, 0xE4, 0xDA);
    case 4:
        return AK_PAL_RGB(0xED, 0xE0, 0xC8);
    case 8:
        return AK_PAL_RGB(0xF2, 0xB1, 0x79);
    case 16:
        return AK_PAL_RGB(0xF5, 0x95, 0x63);
    case 32:
        return AK_PAL_RGB(0xF6, 0x7C, 0x5F);
    case 64:
        return AK_PAL_RGB(0xF6, 0x5E, 0x3B);
    case 128:
        return AK_PAL_RGB(0xED, 0xCF, 0x72);
    case 256:
        return AK_PAL_RGB(0xED, 0xCC, 0x61);
    case 512:
        return AK_PAL_RGB(0xED, 0xC8, 0x50);
    case 1024:
        return AK_PAL_RGB(0xED, 0xC5, 0x3F);
    default:
        return AK_PAL_RGB(0xED, 0xC2, 0x2E);
    }
}

static void draw(void)
{
    char buf[32];
    ui_title("2048", NULL);
    snprintf(buf, sizeof(buf), L("分数 %lu"), (unsigned long)s_score);
    ui_text(10, 26, buf, UI_WHITE, UI_BG);
    snprintf(buf, sizeof(buf), L("最高 %lu"), (unsigned long)s_best);
    int w = ui_text_width(buf);
    ui_text(UI_W - w - 10, 26, buf, UI_DIM, UI_BG);

    const int cell = 38, gap = 6;
    const int board_px = cell * 4 + gap * 3;
    const int x0 = (UI_W - board_px) / 2;
    const int y0 = 48;

    ui_fill(x0 - 4, y0 - 4, board_px + 8, board_px + 8, AK_PAL_RGB(0xBB, 0xAD, 0xA0));
    for (int r = 0; r < 4; r++) {
        for (int c = 0; c < 4; c++) {
            int      x = x0 + c * (cell + gap);
            int      y = y0 + r * (cell + gap);
            uint16_t v = s_board[r][c];
            ui_fill(x, y, cell, cell, v ? tile_color(v) : AK_PAL_RGB(0xCD, 0xC1, 0xB4));
            if (v != 0) {
                snprintf(buf, sizeof(buf), "%u", v);
                uint16_t fg = (v <= 4) ? AK_PAL_RGB(0x77, 0x6E, 0x65) : UI_WHITE;
                ui_text_center_box(x, y, cell, cell, buf, fg, tile_color(v));
            }
        }
    }

    if (s_state == 2) {
        ui_panel(x0 + 10, y0 + board_px / 2 - 30, board_px - 20, 60, UI_ERR);
        ui_text_center_box(x0 + 10, y0 + board_px / 2 - 24, board_px - 20, 22, L("游戏结束"), UI_WHITE,
                           UI_PANEL);
        ui_text_center_box(x0 + 10, y0 + board_px / 2 + 2, board_px - 20, 22, L("K6 重新开始"), UI_DIM,
                           UI_PANEL);
    } else if (s_state == 1) {
        ui_panel(x0 + 10, y0 - 2, board_px - 20, 24, UI_OK);
        ui_text_center_box(x0 + 10, y0 - 2, board_px - 20, 24, L("达成 2048！继续挑战"), UI_WHITE, UI_PANEL);
    }
    ui_hints("K1< K2^ K3> K5v", L("K4撤 K6新 (长按=菜单)"));
}

static void enter(void)
{
    s_rng = tal_system_get_millisecond() | 1U;
    best_load();
    new_game();
}

static void tick(uint32_t now_ms)
{
    (void)now_ms;
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    (void)held_ms;
    switch (k) {
    case 1:
        move(0);
        break;
    case 2:
        move(1);
        break;
    case 3:
        move(2);
        break;
    case 5:
        move(3);
        break;
    case 4:
        undo();
        break;
    case 6:
        new_game();
        sfx_click();
        break;
    default:
        break;
    }
}

static void encoder(int32_t detents)
{
    move(detents > 0 ? 2 : 0);
}

static void encoder_click(void)
{
    undo();
}

const mini_app_t game2048_app = {
    .id            = "2048",
    .name          = "2048",
    .hint_l        = "K1← K2↑ K3→ K5↓",
    .hint_r        = "K4撤 K6新",
    .enter         = enter,
    .leave         = NULL,
    .tick          = tick,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = NULL,
    .voice_reply   = NULL,
};
