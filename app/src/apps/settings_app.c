/**
 * @file settings_app.c
 * @brief Settings Mini App — device info, hardware test, volume/brightness.
 *
 * The hardware-test view mirrors the physical layout: K1..K6 in two rows of
 * three with each key lighting its own WS2812, the encoder in a side panel
 * driving a signed counter + LED7 hue, and a strip showing all seven LEDs.
 */

#include <stdio.h>
#include <string.h>

#include "ak_leds.h"
#include "i18n.h"
#include "mini_app.h"
#include "overlay.h"
#include "sfx.h"
#include "tal_api.h"
#include "ui.h"
#include "voice.h"

#ifndef PROJECT_VERSION
#define PROJECT_VERSION "0.0.0"
#endif

typedef enum {
    SV_MENU = 0,
    SV_DEVICE,
    SV_TEST,
    SV_VOLUME,
    SV_BRIGHT,
    SV_LANG,
} sv_view_t;

#define MENU_N 5

static sv_view_t s_view;
static int       s_sel;
static int       s_lang_sel;
static uint32_t  s_last_tick;

static bool     s_key_down[6];
static int32_t  s_enc_val;
static uint8_t  s_led_rgb[AK_LEDS_COUNT][3];

static const char *s_menu[MENU_N] = {"设备信息", "硬件测试", "音量", "亮度", "语言"};

/* ---- LEDs --------------------------------------------------------------- */

static void leds_all_off(void)
{
    ak_leds_clear();
    memset(s_led_rgb, 0, sizeof(s_led_rgb));
    (void)ak_leds_show();
}

static void led_swatch(uint32_t i, int32_t hue)
{
    uint8_t r, g, b;
    ak_leds_set_hue(i, hue, 48);
    ak_leds_hue_rgb(hue, 255, &r, &g, &b);
    s_led_rgb[i][0] = r;
    s_led_rgb[i][1] = g;
    s_led_rgb[i][2] = b;
}

static void led_enc_update(void)
{
    int32_t hue = ((s_enc_val % (int32_t)AK_LEDS_HUE_STEPS) + (int32_t)AK_LEDS_HUE_STEPS) % (int32_t)AK_LEDS_HUE_STEPS;
    led_swatch(AK_LEDS_COUNT - 1, hue);
    (void)ak_leds_show();
}

static uint16_t led_color(uint32_t i)
{
    return AK_PAL_RGB(s_led_rgb[i][0], s_led_rgb[i][1], s_led_rgb[i][2]);
}

/* ---- views -------------------------------------------------------------- */

static void test_exit(void)
{
    framework_ptt_suppress(false);
    leds_all_off();
    s_view = SV_MENU;
    s_sel  = 0;
    ui_invalidate();
}

static void test_enter(void)
{
    /* The hardware test owns K6 (LED6 + long-press exit), so pause PTT. */
    framework_ptt_suppress(true);
    s_view    = SV_TEST;
    s_enc_val = 0;
    memset(s_key_down, 0, sizeof(s_key_down));
    leds_all_off();
    led_enc_update();
    ui_invalidate();
}

static void activate(void)
{
    sfx_click();
    switch (s_sel) {
    case 0:
        s_view = SV_DEVICE;
        break;
    case 1:
        test_enter();
        break;
    case 2:
        s_view = SV_VOLUME;
        break;
    case 3:
        s_view = SV_BRIGHT;
        break;
    default:
        s_lang_sel = (int)ma_lang_get();
        s_view     = SV_LANG;
        break;
    }
    ui_invalidate();
}

static void back(void)
{
    if (s_view == SV_TEST) {
        test_exit();
        return;
    }
    if (s_view == SV_BRIGHT) {
        overlay_brightness_commit();
    }
    sfx_click();
    s_view = SV_MENU;
    s_sel  = 0;
    ui_invalidate();
}

/* ---- drawing ------------------------------------------------------------ */

static void menu_row(int y, const char *label, const char *value, bool selected)
{
    const int x = 36, w = UI_W - 72, h = 30;
    uint16_t  bg = selected ? UI_SEL : UI_DEEP;
    ui_fill(x, y, w, h, bg);
    ui_frame(x, y, w, h, selected ? UI_ACCENT : UI_RULE);
    ui_text_box(x + 14, y, w - 110, h, label, selected ? UI_WHITE : UI_TEXT, bg);
    int vw = ui_text_width(value);
    ui_text_box(x + w - 14 - vw, y, vw, h, value, selected ? UI_ACCENT : UI_DIM, bg);
}

static void draw_menu(void)
{
    ui_title(L("设置"), "ki-board");

    char vol[8], bri[8];
    snprintf(vol, sizeof(vol), "%d%%", (int)voice_get_volume());
    snprintf(bri, sizeof(bri), "%d%%", (int)overlay_brightness());
    const char *values[MENU_N] = {
        ">", ">", vol, bri, ma_lang_get() == MA_LANG_ZH ? "中文" : "English",
    };
    for (int i = 0; i < MENU_N; i++) {
        menu_row(34 + i * 36, L(s_menu[i]), values[i], i == s_sel);
    }
    ui_hints(L("旋转选择 · 按下进入"), L("K1-K5直达 K6返回"));
}

static void draw_row(int y, const char *label, const char *value, uint16_t vfg)
{
    ui_text_box(14, y, 52, 20, label, UI_DIM, UI_BG);
    ui_text_box(70, y, UI_W - 84, 20, value, vfg, UI_BG);
}

static void draw_device(void)
{
    ui_title(L("设备信息"), L(voice_state_str()));

    voice_ident_t id;
    voice_ident_get(&id);

    char fw[24];
    snprintf(fw, sizeof(fw), "v%s", PROJECT_VERSION);

    draw_row(26, L("型号"), "ki-board T5AI-Core", UI_TEXT);
    draw_row(48, L("固件"), fw, UI_TEXT);
    draw_row(70, "PID", id.pid[0] != '\0' ? id.pid : L("未配置"), id.pid[0] != '\0' ? UI_ACCENT : UI_WARN);
    draw_row(92, "UID", id.uid[0] != '\0' ? id.uid : L("未授权"), id.uid[0] != '\0' ? UI_TEXT : UI_WARN);
    draw_row(114, "KEY", id.key[0] != '\0' ? id.key : L("未授权"), id.key[0] != '\0' ? UI_TEXT : UI_WARN);
    draw_row(136, L("授权"), id.licensed ? L("已配置") : L("未配置"), id.licensed ? UI_OK : UI_WARN);
    draw_row(158, L("云端"), L(voice_state_str()), voice_ready() ? UI_OK : UI_DIM);
    draw_row(180, L("网络"), voice_ready() ? L("在线") : L("离线"), voice_ready() ? UI_OK : UI_WARN);
    draw_row(202, "LED", ak_leds_available() ? L("WS2812 x7 就绪") : L("不可用"),
             ak_leds_available() ? UI_OK : UI_WARN);

    ui_hints(L("UID / KEY 已打码"), L("K6返回"));
}

static void draw_test(void)
{
    ui_title(L("硬件测试"), ak_leds_available() ? "WS2812 x7" : L("LED 离线"));

    /* Keypad: K1 K2 K3 / K4 K5 K6 — same two rows as the board. */
    for (int i = 0; i < 6; i++) {
        int  x    = 10 + (i % 3) * 64;
        int  y    = 30 + (i / 3) * 42;
        bool down = s_key_down[i];
        ui_fill(x, y, 58, 36, down ? UI_SEL : UI_PANEL);
        ui_frame(x, y, 58, 36, down ? UI_ACCENT : UI_RULE);
        char lb[8];
        snprintf(lb, sizeof(lb), "K%d", i + 1);
        ui_text_box(x, y + 2, 58, 18, lb, down ? UI_WHITE : UI_TEXT, down ? UI_SEL : UI_PANEL);
        ui_fill(x + 6, y + 26, 46, 6, s_led_rgb[i][0] | s_led_rgb[i][1] | s_led_rgb[i][2] ? led_color((uint32_t)i)
                                                                                           : UI_BG);
    }

    /* Encoder panel: signed counter + LED7 hue swatch. */
    const int px = 206, py = 30, pw = 104;
    ui_fill(px, py, pw, 78, UI_PANEL);
    ui_frame(px, py, pw, 78, UI_RULE);
    ui_text_center_box(px, py + 4, pw, 18, L("编码器"), UI_ACCENT, UI_PANEL);
    char vb[16];
    snprintf(vb, sizeof(vb), "%+d", (int)s_enc_val);
    ui_text_center_box(px, py + 24, pw, 26, vb, UI_WHITE, UI_PANEL);
    ui_fill(px + 8, py + 56, pw - 16, 12,
            s_led_rgb[AK_LEDS_COUNT - 1][0] | s_led_rgb[AK_LEDS_COUNT - 1][1] | s_led_rgb[AK_LEDS_COUNT - 1][2]
                ? led_color(AK_LEDS_COUNT - 1)
                : UI_BG);
    ui_frame(px + 8, py + 56, pw - 16, 12, UI_RULE);

    /* All seven LEDs at a glance. */
    ui_text_box(10, 120, 30, 20, "LED", UI_DIM, UI_BG);
    for (uint32_t i = 0; i < AK_LEDS_COUNT; i++) {
        int x = 42 + (int)i * 24;
        ui_fill(x, 120, 20, 20, s_led_rgb[i][0] | s_led_rgb[i][1] | s_led_rgb[i][2] ? led_color(i) : UI_PANEL);
        ui_frame(x, 120, 20, 20, UI_RULE);
    }

    ui_text_box(10, 146, UI_W - 20, 20,
                ak_leds_available() ? L("按下按键点亮对应 LED · 旋转编码器试色")
                                    : L("像素驱动不可用 · 仅屏幕按键反馈"),
                UI_DIM, UI_BG);
    ui_text_box(10, 166, UI_W - 20, 20, L("长按编码器 = 全局菜单"), UI_DIM, UI_BG);

    ui_hints(L("按键亮LED 旋转调色相"), L("按下编码器返回"));
}

static void draw_slider(const char *title, const char *label, int value)
{
    ui_title(L(title), NULL);
    ui_fill(80, 96, 160, 12, UI_PANEL);
    ui_frame(80, 96, 160, 12, UI_RULE);
    ui_fill(81, 97, 158 * value / 100, 10, UI_ACCENT);
    char buf[16];
    if (value <= 0) {
        snprintf(buf, sizeof(buf), "%s", L("静音"));
    } else {
        snprintf(buf, sizeof(buf), "%d%%", value);
    }
    ui_text_center_box(80, 118, 160, 22, buf, UI_WHITE, UI_BG);
    ui_text_center_box(60, 180, 200, 18, L("旋转调节 · 按下返回"), UI_DIM, UI_BG);
    ui_hints(L(label), L("旋转调节 按下返回"));
}

static void apply_lang(void)
{
    uint32_t t0 = tal_system_get_millisecond();
    ma_lang_set((ma_lang_t)s_lang_sel);
    uint32_t t1 = tal_system_get_millisecond();
    sfx_click();
    uint32_t t2 = tal_system_get_millisecond();
    if ((uint32_t)(t2 - t0) > 60U) {
        PR_WARN("settings: lang kv %ums sfx %ums", (unsigned)(t1 - t0), (unsigned)(t2 - t1));
    }
    s_view = SV_MENU;
    s_sel  = MENU_N - 1;
    ui_toast(L("语言已切换"), tal_system_get_millisecond());
    ui_invalidate();
}

static void draw_lang(void)
{
    ui_title(L("语言"), "English / 中文");
    const int x = 36, w = UI_W - 72, y0 = 56, h = 34;
    ui_button(x, y0, w, h, "English", s_lang_sel == MA_LANG_EN);
    ui_button(x, y0 + h + 14, w, h, "中文", s_lang_sel == MA_LANG_ZH);
    ui_text_center_box(0, 168, UI_W, 18, L("旋转选择 · 按下确认"), UI_DIM, UI_BG);
    ui_hints(L("旋转选择 · 按下确认"), L("K6返回"));
}

static void draw(void)
{
    switch (s_view) {
    case SV_DEVICE:
        draw_device();
        break;
    case SV_TEST:
        draw_test();
        break;
    case SV_VOLUME:
        draw_slider("音量", "音量", voice_get_volume());
        break;
    case SV_BRIGHT:
        draw_slider("亮度", "亮度", overlay_brightness());
        break;
    case SV_LANG:
        draw_lang();
        break;
    default:
        draw_menu();
        break;
    }
}

/* ---- input -------------------------------------------------------------- */

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (s_view == SV_TEST) {
        if (k < 1 || k > 6) {
            return;
        }
        if (ev == AK_INPUT_EVENT_DOWN) {
            s_key_down[k - 1] = true;
            led_swatch((uint32_t)(k - 1), (k - 1) * 4);
            (void)ak_leds_show();
            ui_invalidate();
        } else if (ev == AK_INPUT_EVENT_UP) {
            s_key_down[k - 1] = false;
            ak_leds_set((uint32_t)(k - 1), 0, 0, 0);
            memset(s_led_rgb[k - 1], 0, 3);
            (void)ak_leds_show();
            ui_invalidate();
        } else if (ev == AK_INPUT_EVENT_LONG && k == 6) {
            test_exit();
        }
        return;
    }
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (s_view == SV_MENU) {
        if (k >= 1 && k <= MENU_N) {
            s_sel = k - 1;
            activate();
        } else if (k == 6) {
            framework_close_to_launcher();
        }
        return;
    }
    if (s_view == SV_LANG) {
        if (k == 1) {
            s_lang_sel = MA_LANG_EN;
            apply_lang();
        } else if (k == 2) {
            s_lang_sel = MA_LANG_ZH;
            apply_lang();
        } else if (k == 6) {
            back();
        }
        return;
    }
    if (k == 6) {
        back();
    }
}

static void encoder(int32_t detents)
{
    if (detents == 0) {
        return;
    }
    switch (s_view) {
    case SV_MENU: {
        int dir = detents > 0 ? 1 : -1;
        for (int32_t i = 0; i < (detents > 0 ? detents : -detents); i++) {
            s_sel = (s_sel + dir + MENU_N) % MENU_N;
        }
        sfx_move();
        break;
    }
    case SV_TEST:
        s_enc_val += detents;
        if (s_enc_val < -99) {
            s_enc_val = -99;
        }
        if (s_enc_val > 99) {
            s_enc_val = 99;
        }
        led_enc_update();
        break;
    case SV_VOLUME: {
        int v = (int)voice_get_volume() + detents * 2;
        voice_set_volume((uint8_t)(v < 0 ? 0 : (v > 100 ? 100 : v)));
        uint32_t now = tal_system_get_millisecond();
        if (now - s_last_tick >= 90U) {
            s_last_tick = now;
            sfx_tick(voice_get_volume());
        }
        break;
    }
    case SV_BRIGHT: {
        int v = (int)overlay_brightness() + detents * 2;
        overlay_brightness_set((uint8_t)(v < 20 ? 20 : (v > 100 ? 100 : v)));
        break;
    }
    case SV_LANG: {
        int32_t n = detents > 0 ? detents : -detents;
        for (int32_t i = 0; i < n; i++) {
            if (detents > 0) {
                if (s_lang_sel < 1) {
                    s_lang_sel++;
                }
            } else if (s_lang_sel > 0) {
                s_lang_sel--;
            }
        }
        sfx_move();
        break;
    }
    default:
        break;
    }
    ui_invalidate();
}

static void encoder_click(void)
{
    switch (s_view) {
    case SV_MENU:
        activate();
        break;
    case SV_TEST:
        test_exit();
        break;
    case SV_LANG:
        apply_lang();
        break;
    default:
        back();
        break;
    }
}

static void enter(void)
{
    framework_ptt_suppress(false);
    s_view    = SV_MENU;
    s_sel     = 0;
    s_enc_val = 0;
    ui_invalidate();
}

static void leave(void)
{
    framework_ptt_suppress(false);
    leds_all_off();
    overlay_brightness_commit();
}

const mini_app_t settings_app = {
    .id            = "settings",
    .name          = "设置",
    .hint_l        = "旋转选择 · 按下进入",
    .hint_r        = "K1-K5直达 K6返回",
    .enter         = enter,
    .leave         = leave,
    .tick          = NULL,
    .draw          = draw,
    .key           = key,
    .encoder       = encoder,
    .encoder_click = encoder_click,
    .voice_text    = NULL,
    .voice_reply   = NULL,
};
