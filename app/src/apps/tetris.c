/**
 * @file tetris.c
 * @brief Tetris mini game — 10x16 board, encoder rotate, keys move/drop.
 */

#include <stdio.h>
#include <string.h>

#include "ak_kv.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"

#define T_COLS 10
#define T_ROWS 16
#define T_CELL 12
#define T_OX   36
#define T_OY   28
#define HI_KEY "ma.tetris.hi"

enum { TS_READY = 0, TS_RUN, TS_PAUSE, TS_DEAD };

/* 4x4 base coordinates for I O T S Z J L */
static const uint8_t BASE[7][4][2] = {
    {{0, 1}, {1, 1}, {2, 1}, {3, 1}},
    {{1, 0}, {2, 0}, {1, 1}, {2, 1}},
    {{0, 1}, {1, 1}, {2, 1}, {1, 0}},
    {{1, 0}, {2, 0}, {0, 1}, {1, 1}},
    {{0, 0}, {1, 0}, {1, 1}, {2, 1}},
    {{0, 0}, {0, 1}, {1, 1}, {2, 1}},
    {{2, 0}, {0, 1}, {1, 1}, {2, 1}},
};

static const uint16_t PIECE_COLOR[7] = {
    AK_PAL_RGB(0x35, 0xC8, 0xE8), /* I */
    AK_PAL_RGB(0xF2, 0xC4, 0x3D), /* O */
    AK_PAL_RGB(0xA8, 0x6B, 0xE0), /* T */
    AK_PAL_RGB(0x4C, 0xC0, 0x6A), /* S */
    AK_PAL_RGB(0xE0, 0x5A, 0x5A), /* Z */
    AK_PAL_RGB(0x4A, 0x8B, 0xE8), /* J */
    AK_PAL_RGB(0xEE, 0x8A, 0x3C), /* L */
};

static uint8_t  s_board[T_ROWS][T_COLS];
static uint8_t  s_bag[7];
static int      s_bag_i = 7;
static uint8_t  s_type;
static uint8_t  s_next_type;
static int      s_rot;
static int      s_px, s_py;
static uint8_t  s_state;
static int      s_score;
static int      s_lines;
static int      s_level;
static int      s_best;
static uint32_t s_last_drop;
static uint32_t s_rng = 0x7E4515A3u;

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
    uint16_t v = (uint16_t)(s_best > 65535 ? 65535 : s_best);
    (void)ak_kv_set(HI_KEY, (const uint8_t *)&v, sizeof(v));
}

static uint8_t bag_next(void)
{
    if (s_bag_i >= 7) {
        for (int i = 0; i < 7; i++) {
            s_bag[i] = (uint8_t)i;
        }
        for (int i = 6; i > 0; i--) {
            int j = (int)(rnd() % (uint32_t)(i + 1));
            uint8_t t = s_bag[i];
            s_bag[i] = s_bag[j];
            s_bag[j] = t;
        }
        s_bag_i = 0;
    }
    return s_bag[s_bag_i++];
}

static void cells_of(uint8_t type, int rot, int out[4][2])
{
    for (int i = 0; i < 4; i++) {
        int x = BASE[type][i][0];
        int y = BASE[type][i][1];
        for (int r = 0; r < rot; r++) {
            int nx = 3 - y;
            y      = x;
            x      = nx;
        }
        out[i][0] = x;
        out[i][1] = y;
    }
}

static bool collide(uint8_t type, int rot, int px, int py)
{
    int c[4][2];
    cells_of(type, rot, c);
    for (int i = 0; i < 4; i++) {
        int x = px + c[i][0];
        int y = py + c[i][1];
        if (x < 0 || x >= T_COLS || y >= T_ROWS) {
            return true;
        }
        if (y >= 0 && s_board[y][x] != 0) {
            return true;
        }
    }
    return false;
}

static uint32_t gravity_ms(void)
{
    int g = 800 - (s_level - 1) * 70;
    return g < 150 ? 150U : (uint32_t)g;
}

static void spawn_piece(void)
{
    s_type = s_next_type;
    s_next_type = bag_next();
    s_rot = 0;
    s_px  = 3;
    s_py  = 0;
    if (collide(s_type, s_rot, s_px, s_py)) {
        s_state = TS_DEAD;
        if (s_score > s_best) {
            s_best = s_score;
            best_save();
        }
        sfx_over();
    }
    s_last_drop = tal_system_get_millisecond();
}

static void lock_piece(void)
{
    int c[4][2];
    cells_of(s_type, s_rot, c);
    for (int i = 0; i < 4; i++) {
        int x = s_px + c[i][0];
        int y = s_py + c[i][1];
        if (y >= 0 && y < T_ROWS && x >= 0 && x < T_COLS) {
            s_board[y][x] = (uint8_t)(s_type + 1);
        }
    }

    int cleared = 0;
    for (int y = T_ROWS - 1; y >= 0;) {
        bool full = true;
        for (int x = 0; x < T_COLS; x++) {
            if (s_board[y][x] == 0) {
                full = false;
                break;
            }
        }
        if (!full) {
            y--;
            continue;
        }
        for (int yy = y; yy > 0; yy--) {
            memcpy(s_board[yy], s_board[yy - 1], T_COLS);
        }
        memset(s_board[0], 0, T_COLS);
        cleared++;
    }
    if (cleared > 0) {
        static const int award[5] = {0, 100, 300, 500, 800};
        s_score += award[cleared] * s_level;
        s_lines += cleared;
        s_level = 1 + s_lines / 10;
        sfx_merge();
    }
    spawn_piece();
    ui_invalidate();
}

static bool try_move(int dx, int dy)
{
    if (collide(s_type, s_rot, s_px + dx, s_py + dy)) {
        return false;
    }
    s_px += dx;
    s_py += dy;
    return true;
}

static void rotate_piece(void)
{
    int nr = (s_rot + 1) & 3;
    static const int kicks[5] = {0, -1, 1, -2, 2};
    for (int i = 0; i < 5; i++) {
        if (!collide(s_type, nr, s_px + kicks[i], s_py)) {
            s_rot = nr;
            s_px += kicks[i];
            sfx_move();
            ui_invalidate();
            return;
        }
    }
}

static void start_game(void)
{
    memset(s_board, 0, sizeof(s_board));
    s_score = 0;
    s_lines = 0;
    s_level = 1;
    s_bag_i = 7;
    s_state = TS_RUN;
    s_next_type = bag_next();
    spawn_piece();
    sfx_click();
    ui_invalidate();
}

static void hard_drop(void)
{
    while (try_move(0, 1)) {
        s_score += 2;
    }
    lock_piece();
}

static void draw_cell(int x, int y, uint16_t color, int cell)
{
    ui_fill(x + 1, y + 1, cell - 2, cell - 2, color);
}

static void draw_piece_preview(int x, int y)
{
    int c[4][2];
    cells_of(s_next_type, 0, c);
    for (int i = 0; i < 4; i++) {
        draw_cell(x + c[i][0] * 10, y + c[i][1] * 10, PIECE_COLOR[s_next_type], 10);
    }
}

static void draw(void)
{
    char line[48];
    snprintf(line, sizeof(line), L("分数 %d"), s_score);
    ui_title(L("俄罗斯方块"), line);

    ui_fill(T_OX - 2, T_OY - 2, T_COLS * T_CELL + 4, T_ROWS * T_CELL + 4, UI_PANEL);
    ui_frame(T_OX - 2, T_OY - 2, T_COLS * T_CELL + 4, T_ROWS * T_CELL + 4, UI_RULE);

    for (int y = 0; y < T_ROWS; y++) {
        for (int x = 0; x < T_COLS; x++) {
            if (s_board[y][x] != 0) {
                draw_cell(T_OX + x * T_CELL, T_OY + y * T_CELL, PIECE_COLOR[s_board[y][x] - 1], T_CELL);
            }
        }
    }
    if (s_state == TS_RUN || s_state == TS_PAUSE) {
        int c[4][2];
        cells_of(s_type, s_rot, c);
        for (int i = 0; i < 4; i++) {
            int x = T_OX + (s_px + c[i][0]) * T_CELL;
            int y = T_OY + (s_py + c[i][1]) * T_CELL;
            draw_cell(x, y, PIECE_COLOR[s_type], T_CELL);
        }
    }

    const int px = 168;
    ui_fill(px, 26, UI_W - px - 8, 194, UI_PANEL);
    ui_frame(px, 26, UI_W - px - 8, 194, UI_RULE);
    ui_text_box(px + 8, 30, 100, 18, L("下一块"), UI_ACCENT, UI_PANEL);
    ui_fill(px + 12, 50, 52, 52, UI_BG);
    ui_frame(px + 12, 50, 52, 52, UI_RULE);
    draw_piece_preview(px + 18, 54);

    snprintf(line, sizeof(line), L("分数 %d"), s_score);
    ui_text_box(px + 8, 112, 130, 18, line, UI_WHITE, UI_PANEL);
    snprintf(line, sizeof(line), L("等级 %d"), s_level);
    ui_text_box(px + 8, 134, 130, 18, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("消行 %d"), s_lines);
    ui_text_box(px + 8, 156, 130, 18, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("最高 %d"), s_best);
    ui_text_box(px + 8, 178, 130, 18, line, UI_DIM, UI_PANEL);
    ui_text_box(px + 8, 200, 140, 16, L("旋转=编码器"), UI_DIM, UI_PANEL);

    if (s_state == TS_READY) {
        const int w = 210, h = 70, x = (UI_W - w) / 2, y = 96;
        ui_dialog(x, y, w, h, L("俄罗斯方块"));
        ui_text_center_box(x, y + 24, w, 18, L("按方向键开始"), UI_WHITE, UI_PANEL);
        ui_text_center_box(x, y + 44, w, 16, L("K1左 K3右 K2下 K4落"), UI_DIM, UI_PANEL);
    } else if (s_state == TS_PAUSE) {
        const int w = 180, h = 48, x = (UI_W - w) / 2, y = 110;
        ui_dialog(x, y, w, h, L("暂停"));
        ui_text_center_box(x, y + 24, w, 18, L("K5 继续"), UI_DIM, UI_PANEL);
    } else if (s_state == TS_DEAD) {
        const int w = 230, h = 76, x = (UI_W - w) / 2, y = 96;
        snprintf(line, sizeof(line), L("游戏结束  得分 %d"), s_score);
        ui_dialog(x, y, w, h, L("叠满了"));
        ui_text_center_box(x, y + 26, w, 18, line, UI_WARN, UI_PANEL);
        ui_text_center_box(x, y + 46, w, 16, L("按方向键重来"), UI_DIM, UI_PANEL);
    }

    ui_hints(L("K1左 K3右 K2降 K4落 K5暂停"), L("旋转"));
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (s_state == TS_READY || s_state == TS_DEAD) {
        if (k == 1 || k == 2 || k == 3 || k == 4 || k == 5) {
            start_game();
        }
        return;
    }
    if (s_state == TS_PAUSE) {
        if (k == 5) {
            s_state = TS_RUN;
            s_last_drop = tal_system_get_millisecond();
            ui_invalidate();
        }
        return;
    }
    switch (k) {
    case 1:
        if (try_move(-1, 0)) {
            sfx_move();
            ui_invalidate();
        }
        break;
    case 2:
        if (try_move(0, 1)) {
            s_last_drop = tal_system_get_millisecond();
        } else {
            lock_piece();
        }
        ui_invalidate();
        break;
    case 3:
        if (try_move(1, 0)) {
            sfx_move();
            ui_invalidate();
        }
        break;
    case 4:
        hard_drop();
        break;
    case 5:
        s_state = TS_PAUSE;
        ui_invalidate();
        break;
    default:
        break;
    }
}

static void encoder(int32_t detents)
{
    if (s_state != TS_RUN || detents == 0) {
        return;
    }
    rotate_piece();
}

static void encoder_click(void)
{
    if (s_state == TS_READY || s_state == TS_DEAD) {
        start_game();
    } else if (s_state == TS_RUN) {
        rotate_piece();
    }
}

static void tick(uint32_t now_ms)
{
    if (s_state != TS_RUN) {
        return;
    }
    if ((int32_t)(now_ms - s_last_drop) >= (int32_t)gravity_ms()) {
        s_last_drop = now_ms;
        if (try_move(0, 1)) {
            ui_invalidate();
        } else {
            lock_piece();
        }
    }
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (s_state == TS_READY || s_state == TS_DEAD) {
        if (strstr(text, "开始") != NULL || strstr(text, "再来") != NULL) {
            start_game();
        }
        return;
    }
    if (strstr(text, "左") != NULL && try_move(-1, 0)) {
        sfx_move();
        ui_invalidate();
    } else if (strstr(text, "右") != NULL && try_move(1, 0)) {
        sfx_move();
        ui_invalidate();
    } else if (strstr(text, "旋转") != NULL || strstr(text, "转") != NULL) {
        rotate_piece();
    } else if (strstr(text, "落下") != NULL || strstr(text, "下") != NULL) {
        hard_drop();
    } else if (strstr(text, "暂停") != NULL && s_state == TS_RUN) {
        s_state = TS_PAUSE;
        ui_invalidate();
    }
}

static void enter(void)
{
    best_load();
    if (s_state == TS_RUN) {
        s_state = TS_PAUSE;
    }
    ui_invalidate();
}

const mini_app_t tetris_app = {
    .id            = "tetris",
    .name          = "方块",
    .hint_l        = "K1左 K3右 K2降 K4落 K5暂停",
    .hint_r        = "旋转=编码器",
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
