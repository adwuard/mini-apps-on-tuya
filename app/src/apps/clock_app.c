/**
 * @file clock_app.c
 * @brief Clock Mini App — big seven-segment time with a split-flip minute roll,
 *        plus three alarms. The alarm service is polled from the framework so
 *        an alarm rings on any screen, not only while this app is open.
 */

#include <stdio.h>
#include <string.h>

#include "ak_kv.h"
#include "ak_leds.h"
#include "bigdigits.h"
#include "clockutil.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#define ALARM_KEY   "ma.cfg.alarm"
#define ALARM_MAGIC 0x4D434131U /* "MCA1" */
#define ALARM_SLOTS 3
#define ALARM_RING_MS 20000U

typedef enum {
    CV_CLOCK = 0,
    CV_ALARM,
} clock_view_t;

typedef struct {
    uint32_t magic;
    uint8_t  ver;
    uint8_t  en; /* bit per slot */
    uint8_t  h[ALARM_SLOTS];
    uint8_t  m[ALARM_SLOTS];
} alarm_db_t;

static alarm_db_t s_db;
static bool       s_loaded;

static clock_view_t s_view;
static int          s_sel;

/* rolling digits */
static char     s_prev[8];
static int      s_seen_hh = -1;
static int      s_seen_mi = -1;
static bool     s_anim;
static uint32_t s_anim_ms;
static uint32_t s_anim_next;

/* alarm service */
static bool     s_ringing;
static uint32_t s_ring_until;
static uint32_t s_ring_next;
static uint32_t s_chk_next;
static uint32_t s_last_chk;  /* minute id last scanned */
static uint32_t s_last_fire; /* minute id that already rang */

static uint32_t now_ms(void)
{
    return tal_system_get_millisecond();
}

static uint32_t since(uint32_t now, uint32_t start)
{
    int32_t d = (int32_t)(now - start);
    return d < 0 ? 0U : (uint32_t)d;
}

static uint32_t minute_id(int y, int m, int d, int hh, int mi)
{
    uint32_t day = (uint32_t)(y < 0 ? 0 : y) * 372U + (uint32_t)m * 31U + (uint32_t)d;
    return day * 1440U + (uint32_t)hh * 60U + (uint32_t)mi;
}

/* ---- alarm store -------------------------------------------------------- */

static void alarm_defaults(void)
{
    memset(&s_db, 0, sizeof(s_db));
    s_db.magic = ALARM_MAGIC;
    s_db.ver   = 1;
    s_db.h[0]  = 7;
    s_db.h[1]  = 12;
    s_db.h[2]  = 22;
    s_db.m[2]  = 30;
}

static void alarm_load(void)
{
    if (s_loaded) {
        return;
    }
    s_loaded = true;
    uint8_t *buf = NULL;
    size_t   len = 0;
    if (ak_kv_get(ALARM_KEY, &buf, &len) == OPRT_OK && buf != NULL) {
        if (len == sizeof(s_db)) {
            memcpy(&s_db, buf, sizeof(s_db));
        }
        ak_kv_free(buf);
    }
    if (s_db.magic != ALARM_MAGIC || s_db.ver != 1) {
        alarm_defaults();
    }
}

static void alarm_save(void)
{
    s_db.magic = ALARM_MAGIC;
    s_db.ver   = 1;
    (void)ak_kv_set(ALARM_KEY, (const uint8_t *)&s_db, sizeof(s_db));
}

static void ring_stop(void)
{
    s_ringing = false;
    ak_leds_clear();
    (void)ak_leds_show();
    ui_invalidate();
}

void clock_alarm_dismiss(void)
{
    if (s_ringing) {
        ring_stop();
    }
}

void clock_alarm_tick(uint32_t now)
{
    alarm_load();

    if (s_ringing) {
        if ((int32_t)(now - s_ring_until) >= 0) {
            ring_stop();
        } else if ((int32_t)(now - s_ring_next) >= 0) {
            s_ring_next = now + 900U;
            sfx_alarm();
            if (ak_leds_available()) {
                uint8_t lvl = (uint8_t)(18U + 22U * ((now / 300U) & 1U));
                ak_leds_set_all((uint8_t)(lvl * 2U), lvl, 0);
                (void)ak_leds_show();
            }
            for (int i = 0; i < ALARM_SLOTS; i++) {
                if ((s_db.en & (1U << i)) && s_db.h[i] == (uint8_t)((s_last_fire % 1440U) / 60U) &&
                    s_db.m[i] == (uint8_t)(s_last_fire % 60U)) {
                    char buf[32];
                    snprintf(buf, sizeof(buf), L("闹钟 %02d:%02d"), s_db.h[i], s_db.m[i]);
                    ui_toast(buf, now);
                    break;
                }
            }
            ui_invalidate();
        }
    }

    /* Minute scan is cheap but not free: twice per second is plenty. */
    if ((int32_t)(now - s_chk_next) < 0) {
        return;
    }
    s_chk_next = now + 500U;

    int y, m, d, wd, hh, mi;
    clock_now(&y, &m, &d, &wd, &hh, &mi);
    uint32_t mid = minute_id(y, m, d, hh, mi);
    if (mid == s_last_chk) {
        return;
    }
    s_last_chk = mid;
    if (s_ringing || mid == s_last_fire) {
        return;
    }
    for (int i = 0; i < ALARM_SLOTS; i++) {
        if ((s_db.en & (1U << i)) && s_db.h[i] == (uint8_t)hh && s_db.m[i] == (uint8_t)mi) {
            s_last_fire = mid;
            s_ringing   = true;
            s_ring_until = now + ALARM_RING_MS;
            s_ring_next  = now;
            ui_invalidate();
            break;
        }
    }
}

/* ---- editing ------------------------------------------------------------ */

static void slot_hour_inc(void)
{
    alarm_load();
    s_db.h[s_sel] = (uint8_t)((s_db.h[s_sel] + 1) % 24);
    s_db.en |= (uint8_t)(1U << s_sel);
    alarm_save();
    sfx_click();
    ui_invalidate();
}

static void slot_min_inc(void)
{
    alarm_load();
    int t = (int)s_db.h[s_sel] * 60 + s_db.m[s_sel] + 5;
    s_db.h[s_sel] = (uint8_t)((t / 60) % 24);
    s_db.m[s_sel] = (uint8_t)(t % 60);
    s_db.en |= (uint8_t)(1U << s_sel);
    alarm_save();
    sfx_click();
    ui_invalidate();
}

static void slot_toggle(void)
{
    alarm_load();
    s_db.en ^= (uint8_t)(1U << s_sel);
    alarm_save();
    sfx_click();
    ui_invalidate();
}

/* ---- drawing ------------------------------------------------------------ */

static void draw_clock(uint32_t now)
{
    int y, m, d, wd, hh, mi;
    clock_now(&y, &m, &d, &wd, &hh, &mi);

    ui_title(L("时钟"), L(voice_state_str()));

    const int x = 83, y0 = 40, dw = 30, dh = 56, gap = 6;
    char      nowbuf[8];
    snprintf(nowbuf, sizeof(nowbuf), "%02d:%02d", hh, mi);

    /* Split flip: new top half lands over the old bottom half, then the whole
     * new time. Two bg bands do the compositing. */
    uint32_t el = s_anim ? since(now, s_anim_ms) : 999U;
    if (el < 70U) {
        bigdigits_draw(x, y0, s_prev, dw, dh, gap, UI_DIM);
        ui_fill(0, y0, UI_W, dh / 2, UI_BG);
        bigdigits_draw(x, y0, nowbuf, dw, dh, gap, UI_WHITE);
        ui_fill(0, y0 + dh / 2, UI_W, dh - dh / 2, UI_BG);
        ui_hline(0, y0 + dh / 2 - 1, UI_W, UI_ACCENT_DEEP);
    } else {
        bigdigits_draw(x, y0, nowbuf, dw, dh, gap, UI_WHITE);
    }

    char date[40];
    clock_fmt_mdwd(date, sizeof(date), m, d, wd);
    ui_text_center_box(0, 108, UI_W, 18, date, UI_TEXT, UI_BG);

    alarm_load();
    char    ab[64] = "";
    uint8_t enm    = s_db.en;
    for (int i = 0; i < ALARM_SLOTS; i++) {
        if (enm & (1U << i)) {
            char one[16];
            snprintf(one, sizeof(one), "%s%02d:%02d", ab[0] != '\0' ? "  " : "", s_db.h[i], s_db.m[i]);
            strncat(ab, one, sizeof(ab) - strlen(ab) - 1);
        }
    }
    if (ab[0] != '\0') {
        ui_text_center_box(0, 128, UI_W, 18, ab, UI_ACCENT, UI_BG);
    } else {
        ui_text_center_box(0, 128, UI_W, 18, L("无闹钟"), UI_DIM, UI_BG);
    }
    ui_text_center_box(0, 150, UI_W, 18, L("长按K6说 现在几点"), UI_DIM, UI_BG);

    ui_hints(L("按下编码器=闹钟"), L("K1闹钟 K4闹钟"));
}

static void draw_alarms(void)
{
    alarm_load();
    ui_title(L("闹钟"), L("K2时 K3分"));

    for (int i = 0; i < ALARM_SLOTS; i++) {
        int      ry = 32 + i * 54;
        bool     sel = (i == s_sel);
        bool     on  = (s_db.en & (1U << i)) != 0;
        uint16_t bg  = sel ? UI_SEL : UI_PANEL;
        ui_fill(12, ry, UI_W - 24, 48, bg);
        ui_frame(12, ry, UI_W - 24, 48, sel ? UI_ACCENT_DEEP : UI_RULE);

        ui_fill(24, ry + 14, 44, 20, on ? UI_OK : UI_DEEP);
        ui_text_center_box(24, ry + 14, 44, 20, on ? L("开") : L("关"), on ? UI_BLACK : UI_DIM,
                           on ? UI_OK : UI_DEEP);

        char tb[8];
        snprintf(tb, sizeof(tb), "%02d:%02d", s_db.h[i], s_db.m[i]);
        bigdigits_draw(84, ry + 6, tb, 22, 36, 4, on ? UI_WHITE : UI_DIM);

        char idx[8];
        snprintf(idx, sizeof(idx), "#%d", i + 1);
        ui_text_box(268, ry + 14, 30, 20, idx, UI_DIM, bg);
    }
    ui_text_center_box(0, 194, UI_W, 18, L("编辑时间会自动开启"), UI_DIM, UI_BG);
    ui_hints(L("旋转选择 按下返回"), L("K4开关"));
}

static void draw(void)
{
    if (s_view == CV_ALARM) {
        draw_alarms();
    } else {
        draw_clock(now_ms());
    }
}

/* ---- input -------------------------------------------------------------- */

static void key(int k, ak_input_event_t ev, uint32_t held)
{
    (void)held;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (s_view == CV_ALARM) {
        if (k == 2) {
            slot_hour_inc();
        } else if (k == 3) {
            slot_min_inc();
        } else if (k == 4) {
            slot_toggle();
        } else if (k == 6) {
            sfx_click();
            s_view = CV_CLOCK;
            ui_invalidate();
        }
        return;
    }
    if (k == 1 || k == 4) {
        sfx_click();
        s_view = CV_ALARM;
        ui_invalidate();
    }
}

static void encoder(int32_t detents)
{
    if (s_view != CV_ALARM || detents == 0) {
        return;
    }
    int dir = detents > 0 ? 1 : -1;
    for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
        s_sel = (s_sel + dir + ALARM_SLOTS) % ALARM_SLOTS;
    }
    ui_invalidate();
}

static void encoder_click(void)
{
    sfx_click();
    s_view = (s_view == CV_ALARM) ? CV_CLOCK : CV_ALARM;
    ui_invalidate();
}

static void tick(uint32_t now)
{
    int y, m, d, wd, hh, mi;
    clock_now(&y, &m, &d, &wd, &hh, &mi);
    if (hh != s_seen_hh || mi != s_seen_mi) {
        if (s_seen_hh >= 0) {
            snprintf(s_prev, sizeof(s_prev), "%02d:%02d", s_seen_hh, s_seen_mi);
            s_anim    = true;
            s_anim_ms = now;
            s_anim_next = now;
        }
        s_seen_hh = hh;
        s_seen_mi = mi;
        ui_invalidate();
    }
    if (s_anim) {
        if (since(now, s_anim_ms) >= 200U) {
            s_anim = false;
            ui_invalidate();
        } else if ((int32_t)(now - s_anim_next) >= 0) {
            s_anim_next = now + 35U;
            ui_invalidate();
        }
    }
}

static void enter(void)
{
    alarm_load();
    s_view       = CV_CLOCK;
    s_sel        = 0;
    s_seen_hh    = -1;
    s_seen_mi    = -1;
    s_anim       = false;
    ui_invalidate();
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (strstr(text, "闹钟") != NULL) {
        s_view = CV_ALARM;
        ui_invalidate();
    }
}

const mini_app_t clock_app = {
    .id            = "clock",
    .name          = "时钟",
    .hint_l        = "按下编码器=闹钟",
    .hint_r        = "K1闹钟 K4闹钟",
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
