/**
 * @file todo.c
 * @brief To-do Mini App — voice + MCP add/complete/delete, key quick actions.
 */

#include <stdio.h>
#include <string.h>

#include "clockutil.h"
#include "event_store.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "ui.h"

static int         s_filter = STORE_TODO_ALL;
static int         s_sel;
static int         s_scroll;
static store_rec_t s_recs[24];
static int         s_rec_n;
static uint32_t    s_gen;
static uint8_t     s_confirm; /* 1 = delete, 2 = clear done */
static uint16_t    s_confirm_id;

static const char *filter_label(int i)
{
    static const char *const zh[3] = {"全部", "待办", "已完成"};
    static const char *const en[3] = {"All", "Open", "Done"};
    int k = (i < 0 || i > 2) ? 0 : i;
    return ma_lang_get() == MA_LANG_EN ? en[k] : zh[k];
}

static int filter_index(void)
{
    return s_filter == STORE_TODO_ALL ? 0 : s_filter == STORE_TODO_OPEN ? 1 : 2;
}

static void reload(void)
{
    s_rec_n = store_todo_list(s_filter, s_recs, 24);
    if (s_sel >= s_rec_n) {
        s_sel = s_rec_n > 0 ? s_rec_n - 1 : 0;
    }
    if (s_sel < 0) {
        s_sel = 0;
    }
    s_gen = store_gen();
    ui_invalidate();
}

static void draw_check(int x, int y, bool done)
{
    ui_frame(x, y, 15, 15, done ? UI_OK : UI_DIM);
    if (done) {
        ui_fill(x + 3, y + 7, 3, 2, UI_OK);
        ui_fill(x + 5, y + 9, 2, 2, UI_OK);
        ui_fill(x + 7, y + 7, 2, 2, UI_OK);
        ui_fill(x + 9, y + 5, 2, 2, UI_OK);
        ui_fill(x + 11, y + 3, 2, 2, UI_OK);
    }
}

static void draw(void)
{
    char buf[64];
    snprintf(buf, sizeof(buf), L("%d 项未完成"), store_todo_open_count());
    ui_title(L("待办"), buf);

    /* filter segments */
    const int seg = (UI_W - 16) / 3;
    for (int i = 0; i < 3; i++) {
        bool on = ((s_filter == STORE_TODO_ALL && i == 0) || (s_filter == STORE_TODO_OPEN && i == 1) ||
                   (s_filter == STORE_TODO_DONE && i == 2));
        ui_fill(8 + i * seg, 24, seg - 4, 20, on ? UI_SEL : UI_PANEL);
        ui_frame(8 + i * seg, 24, seg - 4, 20, on ? UI_ACCENT : UI_RULE);
        ui_text_center_box(8 + i * seg, 24, seg - 4, 20, filter_label(i), on ? UI_WHITE : UI_DIM,
                           on ? UI_SEL : UI_PANEL);
    }

    if (s_rec_n == 0) {
        ui_text_center_box(0, 90, UI_W, 20,
                           s_filter == STORE_TODO_DONE ? L("还没有完成的事项") : L("清单是空的"), UI_DIM, UI_BG);
        ui_text_center_box(0, 114, UI_W, 20, L("长按 K6 说：提醒我明天买牛奶"), UI_DIM, UI_BG);
    } else {
        const int visible = 5, row_h = 30;
        if (s_sel < s_scroll) {
            s_scroll = s_sel;
        }
        if (s_sel >= s_scroll + visible) {
            s_scroll = s_sel - visible + 1;
        }
        for (int i = 0; i < s_rec_n; i++) {
            int row = i - s_scroll;
            if (row < 0 || row >= visible) {
                continue;
            }
            int  y   = 48 + row * row_h;
            bool cur = (i == s_sel);
            bool done = (s_recs[i].flags & STORE_F_DONE) != 0;
            if (cur) {
                ui_fill(6, y, UI_W - 12, row_h - 2, UI_SEL);
                ui_frame(6, y, UI_W - 12, row_h - 2, UI_ACCENT);
            }
            draw_check(14, y + 6, done);
            ui_text_box(38, y, UI_W - 130, row_h - 2, s_recs[i].title,
                        done ? UI_DIM : (cur ? UI_WHITE : UI_TEXT), cur ? UI_SEL : UI_BG);
            if (s_recs[i].flags & STORE_F_HAS_DAY) {
                snprintf(buf, sizeof(buf), "%d/%d", s_recs[i].m, s_recs[i].d);
                int w = ui_text_width(buf);
                ui_text_box(UI_W - w - 14, y, w, row_h - 2, buf, cur ? UI_ACCENT : UI_WARN,
                            cur ? UI_SEL : UI_BG);
            }
        }
        ui_text(10, 202, filter_label(filter_index()), UI_DIM, UI_BG);
    }
    ui_hints(L("K1筛选 K2删 K3清完成 K4勾"), L("K6说 长按=菜单"));

    if (s_confirm) {
        const int w = 230, h = 96, x = (UI_W - w) / 2, y = 72;
        ui_dialog(x, y, w, h, s_confirm == 1 ? L("删除这一项？") : L("清除全部已完成？"));
        if (s_confirm == 1 && s_rec_n > 0) {
            ui_text_center_box(x, y + 30, w, 20, s_recs[s_sel].title, UI_WHITE, UI_PANEL);
        }
        ui_text_center_box(x, y + 58, w, 20, L("K3 确认   K4 取消"), UI_DIM, UI_PANEL);
    }
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (s_confirm) {
        if (k == 3) {
            if (s_confirm == 1) {
                store_todo_delete(s_confirm_id);
            } else {
                store_rec_t all[STORE_MAX_TODO];
                int         n = store_todo_list(STORE_TODO_DONE, all, STORE_MAX_TODO);
                for (int i = 0; i < n; i++) {
                    store_todo_delete(all[i].id);
                }
            }
            s_confirm = 0;
            sfx_click();
            reload();
        } else if (k == 4) {
            s_confirm = 0;
            ui_invalidate();
        }
        return;
    }
    switch (k) {
    case 1:
        s_filter = (s_filter + 1) % 3;
        s_sel    = 0;
        s_scroll = 0;
        reload();
        break;
    case 2:
        if (s_rec_n > 0) {
            s_confirm    = 1;
            s_confirm_id = s_recs[s_sel].id;
            ui_invalidate();
        }
        break;
    case 3: {
        store_rec_t probe[1];
        if (store_todo_list(STORE_TODO_DONE, probe, 1) > 0) {
            s_confirm = 2;
            ui_invalidate();
        }
        break;
    }
    case 4:
        if (s_rec_n > 0) {
            store_todo_set_done(s_recs[s_sel].id, (s_recs[s_sel].flags & STORE_F_DONE) == 0);
            sfx_click();
            reload();
        }
        break;
    default:
        break;
    }
}

static void encoder(int32_t detents)
{
    if (s_rec_n == 0) {
        return;
    }
    int dir = detents > 0 ? 1 : -1;
    for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
        s_sel = (s_sel + dir + s_rec_n) % s_rec_n;
    }
    ui_invalidate();
}

static void encoder_click(void)
{
    if (s_rec_n > 0) {
        store_todo_set_done(s_recs[s_sel].id, (s_recs[s_sel].flags & STORE_F_DONE) == 0);
        sfx_click();
        reload();
    }
}

static void enter(void)
{
    reload();
}

static void tick(uint32_t now_ms)
{
    (void)now_ms;
    if (store_gen() != s_gen) {
        reload();
    }
}

static void voice_reply(const char *text, bool done)
{
    (void)text;
    (void)done;
    reload();
}

const mini_app_t todo_app = {
    .id            = "todo",
    .name          = "待办",
    .hint_l        = "K1筛选 K2删 K3清完成 K4勾",
    .hint_r        = "K6说 长按=菜单",
    .enter         = enter,
    .leave         = NULL,
    .tick          = tick,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = NULL,
    .voice_reply   = voice_reply,
};
