/**
 * @file calendar.c
 * @brief Calendar Mini App — month/week/day views, cloud voice + MCP events.
 */

#include <stdio.h>
#include <string.h>

#include "clockutil.h"
#include "event_store.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "ui.h"

typedef enum { V_DAY = 0, V_WEEK, V_MONTH } view_t;

static view_t       s_view = V_MONTH;
static int          s_cy, s_cm, s_cd;
static int          s_y0, s_m0, s_d0, s_wd0;
static int          s_sel;
static int          s_scroll;
static store_rec_t  s_recs[16];
static int          s_rec_n;
static uint32_t     s_gen;
static uint8_t      s_confirm; /* 1 = delete ask */
static uint16_t     s_confirm_id;

static bool is_today(int y, int m, int d)
{
    return y == s_y0 && m == s_m0 && d == s_d0;
}

static void reload(void)
{
    s_rec_n = store_cal_list_day(s_cy, s_cm, s_cd, s_recs, 16);
    if (s_sel >= s_rec_n) {
        s_sel = s_rec_n > 0 ? s_rec_n - 1 : 0;
    }
    if (s_sel < 0) {
        s_sel = 0;
    }
    s_gen = store_gen();
    ui_invalidate();
}

static void goto_today(void)
{
    s_cy = s_y0;
    s_cm = s_m0;
    s_cd = s_d0;
    s_sel  = 0;
    s_scroll = 0;
    reload();
}

static void move_day(int delta)
{
    clock_date_add(&s_cy, &s_cm, &s_cd, delta);
    s_sel = 0;
    reload();
}

/* ---- month view -------------------------------------------------------- */

static void draw_month(void)
{
    char buf[48];
    clock_fmt_ym(buf, sizeof(buf), s_cy, s_cm);
    ui_title(L("日历"), buf);

    const int cell_w = 44, x0 = 6, y0 = 24;
    for (int i = 0; i < 7; i++) {
        ui_text_center_box(x0 + i * cell_w, y0, cell_w, 16, clock_wday_name((i + 1) % 7), UI_DIM, UI_BG);
    }

    int first_wd = clock_wday(s_cy, s_cm, 1);
    int col0     = (first_wd + 6) % 7; /* Monday first */
    int dim      = clock_days_in_month(s_cy, s_cm);

    const int gy = 42, cell_h = 26;
    for (int day = 1; day <= dim; day++) {
        int idx = col0 + day - 1;
        int r   = idx / 7, c = idx % 7;
        int x   = x0 + c * cell_w, y = gy + r * cell_h;
        bool cur = (day == s_cd);
        bool today = is_today(s_cy, s_cm, day);
        if (cur) {
            ui_fill(x + 1, y, cell_w - 2, cell_h - 2, UI_SEL);
            ui_frame(x + 1, y, cell_w - 2, cell_h - 2, UI_ACCENT);
        } else if (today) {
            ui_frame(x + 1, y, cell_w - 2, cell_h - 2, UI_RULE);
        }
        snprintf(buf, sizeof(buf), "%d", day);
        uint16_t fg = cur ? UI_WHITE : today ? UI_ACCENT : UI_TEXT;
        ui_text_center_box(x, y + 2, cell_w, 16, buf, fg, cur ? UI_SEL : UI_BG);
        if (store_cal_count_day(s_cy, s_cm, day) > 0) {
            ui_fill(x + cell_w / 2 - 2, y + cell_h - 8, 4, 3, cur ? UI_WHITE : UI_WARN);
        }
    }

    char line[64];
    clock_fmt_mdwd(line, sizeof(line), s_cm, s_cd, clock_wday(s_cy, s_cm, s_cd));
    ui_text(10, 202, line, UI_ACCENT, UI_BG);
    ui_hints(L("K1日 K2周 K3月 K4今天"), L("K6说 长按=菜单"));
}

/* ---- week view --------------------------------------------------------- */

static void draw_week(void)
{
    int wy = s_cy, wm = s_cm, wd = s_cd;
    int offset = (clock_wday(wy, wm, wd) + 6) % 7;
    clock_date_add(&wy, &wm, &wd, -offset);

    int sm = wm, sd = wd;
    clock_date_add(&wy, &wm, &wd, 6);
    char right[48];
    snprintf(right, sizeof(right), "%d/%d - %d/%d", sm, sd, wm, wd);
    ui_title(L("日历 · 周"), right);

    clock_date_add(&wy, &wm, &wd, -6);
    for (int i = 0; i < 7; i++) {
        int y = 26 + i * 27;
        bool cur = (i == s_sel);
        if (cur) {
            ui_fill(6, y, UI_W - 12, 25, UI_SEL);
            ui_frame(6, y, UI_W - 12, 25, UI_ACCENT);
        }
        char day[24];
        snprintf(day, sizeof(day), "%s %d/%d", clock_wday_name(clock_wday(wy, wm, wd)), wm, wd);
        ui_text_box(12, y, 86, 25, day, cur ? UI_WHITE : (is_today(wy, wm, wd) ? UI_ACCENT : UI_TEXT),
                    cur ? UI_SEL : UI_BG);
        store_rec_t one[1];
        int         n = store_cal_list_day(wy, wm, wd, one, 1);
        if (n > 0) {
            ui_text_box(102, y, UI_W - 116, 25, one[0].title, cur ? UI_WHITE : UI_DIM,
                        cur ? UI_SEL : UI_BG);
        } else {
            ui_text_box(102, y, UI_W - 116, 25, "—", cur ? UI_WHITE : UI_DIM, cur ? UI_SEL : UI_BG);
        }
        clock_date_add(&wy, &wm, &wd, 1);
    }
    ui_hints(L("K1日 K2周 K3月 K4今天"), L("K6说 长按=菜单"));
}

/* ---- day view ---------------------------------------------------------- */

static void draw_day(void)
{
    char buf[64];
    clock_fmt_mdwd(buf, sizeof(buf), s_cm, s_cd, clock_wday(s_cy, s_cm, s_cd));
    ui_title(L("日历"), buf);

    if (s_rec_n == 0) {
        ui_text_center_box(0, 100, UI_W, 20, L("这一天还没有日程"), UI_DIM, UI_BG);
        ui_text_center_box(0, 122, UI_W, 20, L("长按 K6 说：明天下午3点开会"), UI_DIM, UI_BG);
    } else {
        const int visible = 6, row_h = 25;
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
            int  y   = 26 + row * row_h;
            bool cur = (i == s_sel);
            if (cur) {
                ui_fill(6, y, UI_W - 12, row_h - 2, UI_SEL);
                ui_frame(6, y, UI_W - 12, row_h - 2, UI_ACCENT);
            }
            if (s_recs[i].flags & STORE_F_HAS_TIME) {
                snprintf(buf, sizeof(buf), "%02u:%02u", s_recs[i].start / 60U, s_recs[i].start % 60U);
            } else {
                snprintf(buf, sizeof(buf), "%s", L("全天"));
            }
            ui_text_box(12, y, 44, row_h - 2, buf, cur ? UI_WHITE : UI_ACCENT, cur ? UI_SEL : UI_BG);
            ui_text_box(62, y, UI_W - 76, row_h - 2, s_recs[i].title, cur ? UI_WHITE : UI_TEXT,
                        cur ? UI_SEL : UI_BG);
        }
        snprintf(buf, sizeof(buf), L("%d 项日程"), s_rec_n);
        ui_text(10, 202, buf, UI_DIM, UI_BG);
    }
    ui_hints(L("K1日 K2周 K3月 K4今天 K5删除"), L("K6说 长按=菜单"));
}

static void draw(void)
{
    switch (s_view) {
    case V_MONTH:
        draw_month();
        break;
    case V_WEEK:
        draw_week();
        break;
    default:
        draw_day();
        break;
    }

    if (s_confirm) {
        const int w = 220, h = 96, x = (UI_W - w) / 2, y = 72;
        ui_dialog(x, y, w, h, L("删除日程？"));
        ui_text_center_box(x, y + 30, w, 20, s_recs[s_sel].title, UI_WHITE, UI_PANEL);
        ui_text_center_box(x, y + 58, w, 20, L("K5 确认   K4 取消"), UI_DIM, UI_PANEL);
    }
}

/* ---- input ------------------------------------------------------------- */

static void set_view(view_t v)
{
    s_view = v;
    s_sel  = (v == V_WEEK) ? (clock_wday(s_cy, s_cm, s_cd) + 6) % 7 : 0;
    reload();
    ui_invalidate();
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (s_confirm) {
        if (k == 5) {
            store_cal_delete(s_confirm_id);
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
        set_view(V_DAY);
        break;
    case 2:
        set_view(V_WEEK);
        break;
    case 3:
        set_view(V_MONTH);
        break;
    case 4:
        goto_today();
        break;
    case 5:
        if (s_view == V_DAY && s_rec_n > 0) {
            s_confirm    = 1;
            s_confirm_id = s_recs[s_sel].id;
            ui_invalidate();
        }
        break;
    default:
        break;
    }
}

static void encoder(int32_t detents)
{
    int dir = detents > 0 ? 1 : -1;
    if (s_view == V_MONTH) {
        move_day(dir);
        return;
    }
    if (s_view == V_WEEK) {
        move_day(dir);
        s_sel = (clock_wday(s_cy, s_cm, s_cd) + 6) % 7;
        ui_invalidate();
        return;
    }
    for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
        s_sel += dir;
        if (s_sel < 0) {
            s_sel = s_rec_n > 0 ? s_rec_n - 1 : 0;
        }
        if (s_sel >= s_rec_n) {
            s_sel = 0;
        }
    }
    ui_invalidate();
}

static void encoder_click(void)
{
    if (s_view == V_MONTH) {
        set_view(V_DAY);
    } else if (s_view == V_DAY) {
        set_view(V_WEEK);
    } else {
        set_view(V_MONTH);
    }
}

static void enter(void)
{
    int hh = 0, mi = 0;
    clock_now(&s_y0, &s_m0, &s_d0, &s_wd0, &hh, &mi);
    goto_today();
    set_view(V_MONTH);
}

static void tick(uint32_t now_ms)
{
    (void)now_ms;
    if (store_gen() != s_gen) {
        reload();
    }
}

static void voice_text(const char *text)
{
    (void)text;
    ui_invalidate();
}

static void voice_reply(const char *text, bool done)
{
    (void)text;
    (void)done;
    reload();
}

const mini_app_t calendar_app = {
    .id            = "calendar",
    .name          = "日历",
    .hint_l        = "K1日 K2周 K3月 K4今天",
    .hint_r        = "K6说 长按=菜单",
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
