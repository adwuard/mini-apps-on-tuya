/**
 * @file habit_app.c
 * @brief Habit check-in Mini App — 7-day rolling grid, streaks, voice add/mark.
 *
 * Habits are also managed by the cloud AI through the habit_* MCP tools, so
 * every access goes through the locked habit_store instead of local state.
 */

#include <stdio.h>
#include <string.h>

#include "ak_leds.h"
#include "habit_store.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#define H_ROW_X 8
#define H_ROW_W (UI_W - 16)
#define H_ROW_H 20
#define H_ROW_Y0 30
#define H_ROW_DY 24

static int  s_sel;
static bool s_init;

static void celebrate(void)
{
    sfx_win();
    if (!ak_leds_available()) {
        return;
    }
    for (uint32_t i = 0; i < AK_LEDS_COUNT; i++) {
        ak_leds_set_hue(i, (int32_t)i * 3, 42);
    }
    (void)ak_leds_show();
}

static int selected_id(void)
{
    habit_rec_t r;
    int         n = habit_count();
    if (n <= 0) {
        return -1;
    }
    if (s_sel >= n) {
        s_sel = n - 1;
    }
    return habit_get(s_sel, &r) ? (int)r.id : -1;
}

static void toggle_selected(void)
{
    int id = selected_id();
    if (id < 0) {
        return;
    }
    bool now_done = habit_toggle_today(id);
    if (now_done) {
        sfx_click();
        if (habit_undone_today() == 0) {
            celebrate();
            ui_toast(L("今日全部完成"), tal_system_get_millisecond());
        }
    } else {
        sfx_move();
    }
    ui_invalidate();
}

static const char *const s_presets[] = {"冥想", "早睡", "记账", "拉伸", "背单词", "吃水果"};

static void quick_add(void)
{
    uint32_t now = tal_system_get_millisecond();
    if (habit_count() >= HABIT_MAX) {
        ui_toast(L("习惯已满"), now);
        return;
    }
    for (size_t p = 0; p < sizeof(s_presets) / sizeof(s_presets[0]); p++) {
        bool used = false;
        for (int i = 0; i < habit_count(); i++) {
            habit_rec_t r;
            if (habit_get(i, &r) && strcmp(r.name, s_presets[p]) == 0) {
                used = true;
                break;
            }
        }
        if (!used) {
            habit_add(s_presets[p]);
            sfx_merge();
            ui_toast(L("已添加"), now);
            ui_invalidate();
            return;
        }
    }
    ui_toast(L("预设已用完"), now);
}

static void delete_selected(void)
{
    int id = selected_id();
    if (id < 0) {
        return;
    }
    habit_delete(id);
    sfx_over();
    ui_toast(L("已删除"), tal_system_get_millisecond());
    ui_invalidate();
}

/* ---- drawing ------------------------------------------------------------ */

static void draw(void)
{
    int n     = habit_count();
    int total = n;
    int done  = 0;
    for (int i = 0; i < n; i++) {
        habit_rec_t r;
        if (habit_get(i, &r) && (r.mask & 0x01U)) {
            done++;
        }
    }

    char right[16];
    snprintf(right, sizeof(right), "%d/%d", done, total);
    ui_title(L("习惯"), right);

    if (n == 0) {
        ui_text_center_box(0, 96, UI_W, 20, L("还没有习惯"), UI_DIM, UI_BG);
        ui_text_center_box(0, 122, UI_W, 20, L("K1 快速添加 或 长按K6说 添加习惯冥想"), UI_ACCENT, UI_BG);
        ui_hints(L("K1添加"), L("长按K6语音"));
        return;
    }

    for (int i = 0; i < n && i < HABIT_MAX; i++) {
        habit_rec_t r;
        if (!habit_get(i, &r)) {
            break;
        }
        int      y   = H_ROW_Y0 + i * H_ROW_DY;
        bool     sel = (i == s_sel);
        uint16_t bg  = sel ? UI_SEL : UI_PANEL;
        ui_fill(H_ROW_X, y, H_ROW_W, H_ROW_H, bg);
        ui_frame(H_ROW_X, y, H_ROW_W, H_ROW_H, sel ? UI_ACCENT_DEEP : UI_RULE);

        ui_text_box(H_ROW_X + 6, y, 104, H_ROW_H, L(r.name), sel ? UI_WHITE : UI_TEXT, bg);

        /* Seven days, left = 6 days ago .. right = today. */
        for (int d = 6; d >= 0; d--) {
            int  x    = H_ROW_X + 112 + (6 - d) * 16;
            bool on   = (r.mask & (1U << d)) != 0;
            ui_fill(x, y + 3, 14, 14, on ? UI_OK : UI_DEEP);
            ui_frame(x, y + 3, 14, 14, d == 0 ? UI_ACCENT : UI_RULE);
        }

        char st[16];
        int  streak = habit_streak((int)r.id);
        snprintf(st, sizeof(st), L("连%d天"), streak > 99 ? 99 : streak);
        ui_text_box(H_ROW_X + 226, y, 40, H_ROW_H, streak > 0 ? st : "-", streak > 0 ? UI_ACCENT : UI_DIM,
                    bg);

        bool td = (r.mask & 0x01U) != 0;
        ui_fill(H_ROW_X + 272, y + 3, 18, 14, td ? UI_OK : UI_DEEP);
        ui_frame(H_ROW_X + 272, y + 3, 18, 14, td ? UI_OK : UI_RULE);
        if (td) {
            ui_fill(H_ROW_X + 277, y + 7, 8, 6, UI_BLACK);
        }
    }

    ui_hints(L("旋转选择 按下=打卡"), L("K1加 K5删 K6说"));
}

/* ---- input -------------------------------------------------------------- */

static void key(int k, ak_input_event_t ev, uint32_t held)
{
    (void)held;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (k == 4) {
        toggle_selected();
    } else if (k == 1) {
        quick_add();
    } else if (k == 5) {
        delete_selected();
    }
}

static void encoder(int32_t detents)
{
    int n = habit_count();
    if (n <= 0 || detents == 0) {
        return;
    }
    int dir = detents > 0 ? 1 : -1;
    for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
        s_sel = (s_sel + dir + n) % n;
    }
    sfx_move();
    ui_invalidate();
}

static void encoder_click(void)
{
    toggle_selected();
}

static void enter(void)
{
    if (!s_init) {
        s_init = true;
        s_sel  = 0;
    }
    ui_invalidate();
}

static void leave(void)
{
    if (ak_leds_available()) {
        ak_leds_clear();
        (void)ak_leds_show();
    }
}

/* "添加习惯冥想" -> "冥想"; returns NULL when no usable tail. */
static const char *after_key(const char *text, const char *key)
{
    const char *p = strstr(text, key);
    if (p == NULL) {
        return NULL;
    }
    p += strlen(key);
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
    return *p != '\0' ? p : NULL;
}

static int find_by_name(const char *text)
{
    int n = habit_count();
    for (int i = 0; i < n; i++) {
        habit_rec_t r;
        if (habit_get(i, &r) && r.name[0] != '\0' && strstr(text, r.name) != NULL) {
            return (int)r.id;
        }
    }
    return -1;
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    uint32_t now = tal_system_get_millisecond();

    if (strstr(text, "删除") != NULL) {
        int id = find_by_name(text);
        if (id >= 0) {
            habit_delete(id);
            ui_toast(L("已删除"), now);
            ui_invalidate();
        }
        return;
    }
    const char *add = after_key(text, "习惯");
    if ((strstr(text, "添加") != NULL || strstr(text, "新增") != NULL || strstr(text, "加个") != NULL) &&
        add != NULL) {
        char name[HABIT_NAME_MAX];
        size_t n = 0;
        while (add[n] != '\0' && n + 1 < sizeof(name)) {
            name[n] = add[n];
            n++;
        }
        name[n] = '\0';
        if (habit_add(name) >= 0) {
            sfx_merge();
            ui_toast(L("已添加"), now);
            ui_invalidate();
        }
        return;
    }

    int id = find_by_name(text);
    if (id >= 0) {
        habit_set_today(id, true);
        if (habit_undone_today() == 0) {
            celebrate();
            ui_toast(L("今日全部完成"), now);
        } else {
            sfx_click();
            ui_toast(L("已打卡"), now);
        }
        ui_invalidate();
    }
}

const mini_app_t habit_app = {
    .id            = "habit",
    .name          = "习惯",
    .hint_l        = "旋转选择 按下=打卡",
    .hint_r        = "K1加 K5删 K6说",
    .enter         = enter,
    .leave         = leave,
    .tick          = NULL,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = voice_text,
    .voice_reply   = NULL,
};
