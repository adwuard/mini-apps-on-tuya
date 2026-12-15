/**
 * @file sounds.c
 * @brief 声音 app — network MP3 radio (ai_audio background player) and
 *        locally synthesized soundscapes (rain / waves / fire / white noise).
 *
 * Only one source plays at a time; the 7 WS2812s act as a level meter.
 */

#include <stdio.h>
#include <string.h>

#include "ai_audio_player.h"
#include "ak_leds.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "tdl_audio_manage.h"
#include "ui.h"
#include "voice.h"

/* Stability build: see sfx.c — any codec open faults CPU1 via the AEC/VAD
 * input path, so the sounds app reports "unavailable" instead of playing. */
#ifndef AK_AUDIO_MUTE
#define AK_AUDIO_MUTE 1
#endif

enum { SM_RADIO = 0, SM_SCAPE };

enum { SC_RAIN = 0, SC_WAVE, SC_FIRE, SC_NOISE, SC_COUNT };

typedef struct {
    const char *name;
    const char *url;
} station_t;

static const station_t STATIONS[] = {
    {"Groove Salad", "http://ice1.somafm.com/groovesalad-128-mp3"},
    {"Drone Zone", "http://ice1.somafm.com/dronezone-128-mp3"},
    {"Deep Space", "http://ice1.somafm.com/deepspaceone-128-mp3"},
    {"Radio Paradise", "http://stream.radioparadise.com/mp3-128"},
};
#define RADIO_COUNT ((int)(sizeof(STATIONS) / sizeof(STATIONS[0])))

static const char *SCAPE_NAMES[SC_COUNT] = {"雨声", "海浪", "炉火", "白噪"};

static int      s_mode;
static int      s_sel;
static bool     s_radio_on;
static bool     s_radio_ok;
static bool     s_radio_err;
static uint32_t s_radio_start_ms;
static volatile bool s_sc_on;
static volatile int  s_sc_mode;
static volatile bool s_sc_err;
static TDL_AUDIO_HANDLE_T s_ah;
static THREAD_HANDLE      s_sc_thread;

static uint8_t  s_lvl[7];
static uint8_t  s_hue;
static uint32_t s_vis_ms;
static uint32_t s_rng = 0x2545F491u;
static uint32_t s_noise_x = 0x9E3779B9u;
static int32_t  s_lp, s_lp2, s_crack, s_ph;

static uint32_t rnd(void)
{
    s_rng ^= s_rng << 13;
    s_rng ^= s_rng >> 17;
    s_rng ^= s_rng << 5;
    return s_rng;
}

/* --- local soundscape synthesis ------------------------------------------ */

#define SC_CHUNK 480

static int16_t s_pcm[SC_CHUNK];

static int32_t sc_sample(void)
{
    s_noise_x ^= s_noise_x << 13;
    s_noise_x ^= s_noise_x >> 17;
    s_noise_x ^= s_noise_x << 5;
    int32_t n = (int32_t)(s_noise_x >> 16) - 32768;

    int32_t v;
    switch (s_sc_mode) {
    case SC_WAVE:
        s_lp += (n - s_lp) >> 6;
        s_ph = (s_ph + 1) & 0xFFFF;
        {
            int32_t tri = s_ph < 32768 ? s_ph : 65535 - s_ph;
            int32_t amp = 2500 + tri * 28000 / 32768;
            v = (s_lp >> 1) * amp >> 15;
        }
        break;
    case SC_FIRE:
        s_lp += (n - s_lp) >> 7;
        v = s_lp >> 1;
        if ((rnd() % 3000u) == 0) {
            s_crack = 26000;
        }
        s_crack = s_crack * 250 / 256;
        v += s_crack / 2;
        break;
    case SC_NOISE:
        s_lp2 += (n - s_lp2) >> 2;
        v = s_lp2 / 2;
        break;
    case SC_RAIN:
    default:
        s_lp += (n - s_lp) >> 3;
        v = (n - s_lp) >> 1;
        {
            s_ph = (s_ph + 3) & 0xFFFF;
            int32_t mod = 18000 + ((s_ph >> 8) & 0x3F) * 700;
            v = v * mod >> 15;
        }
        break;
    }

    if (v > 30000) {
        v = 30000;
    } else if (v < -30000) {
        v = -30000;
    }
    return v;
}

static bool sc_ensure_audio(void)
{
#if AK_AUDIO_MUTE
    return false;
#endif
    if (s_ah != NULL) {
        return true;
    }
    if (tdl_audio_find("audio_codec", &s_ah) != OPRT_OK) {
        s_ah = NULL;
        return false;
    }
    if (tdl_audio_open(s_ah, NULL) != OPRT_OK) {
        s_ah = NULL;
        return false;
    }
    tdl_audio_volume_set(s_ah, voice_get_volume());
    return true;
}

static void scape_thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (!s_sc_on) {
            tal_system_sleep(20);
            continue;
        }
        if (!sc_ensure_audio()) {
            s_sc_err = true;
            s_sc_on  = false;
            ui_invalidate();
            continue;
        }
        for (int i = 0; i < SC_CHUNK; i++) {
            s_pcm[i] = (int16_t)sc_sample();
        }
        (void)tdl_audio_play(s_ah, (uint8_t *)s_pcm, SC_CHUNK * 2U);
        tal_system_sleep(2);
    }
}

static void scape_ensure_thread(void)
{
    if (s_sc_thread != NULL) {
        return;
    }
    THREAD_CFG_T cfg = {
        .stackDepth = 4096,
        .priority   = THREAD_PRIO_1,
        .thrdname   = "ma_scape",
    };
    if (tal_thread_create_and_start(&s_sc_thread, NULL, NULL, scape_thread, NULL, &cfg) != OPRT_OK) {
        PR_ERR("sounds: scape thread create failed");
        s_sc_thread = NULL;
    }
}

/* --- playback control ----------------------------------------------------- */

static void leds_off(void)
{
    ak_leds_clear();
    (void)ak_leds_show();
    memset(s_lvl, 0, sizeof(s_lvl));
}

static void stop_all(void)
{
    if (s_radio_on || s_radio_ok) {
        (void)ai_audio_player_stop(AI_AUDIO_PLAYER_BG);
    }
    s_radio_on = false;
    s_radio_ok = false;
    if (s_sc_on) {
        s_sc_on = false;
        if (s_ah != NULL) {
            (void)tdl_audio_play_stop(s_ah);
        }
    }
    leds_off();
    ui_invalidate();
}

static void start_radio(void)
{
    stop_all();
#if AK_AUDIO_MUTE
    s_radio_ok  = false;
    s_radio_err = true;
    ui_invalidate();
    return;
#endif
    AI_MUSIC_SRC_T src = {0};
    src.url    = (char *)STATIONS[s_sel].url;
    src.format = AI_AUDIO_CODEC_MP3;
    AI_AUDIO_MUSIC_T music = {0};
    music.src_cnt   = 1;
    music.src_array = &src;
    (void)ai_audio_play_music(&music);
    s_radio_on       = true;
    s_radio_ok       = false;
    s_radio_err      = false;
    s_radio_start_ms = tal_system_get_millisecond();
    ui_invalidate();
}

static void start_scape(void)
{
    stop_all();
    scape_ensure_thread();
    if (s_sc_thread == NULL) {
        s_sc_err = true;
        ui_invalidate();
        return;
    }
    s_sc_err  = false;
    s_sc_mode = s_sel;
    s_sc_on   = true;
    s_ph      = 0;
    s_lp      = 0;
    s_lp2     = 0;
    s_crack   = 0;
    ui_invalidate();
}

static bool playing(void)
{
    return s_radio_on || s_sc_on;
}

static void toggle_play(void)
{
    if (playing()) {
        stop_all();
        return;
    }
    if (s_mode == SM_RADIO) {
        start_radio();
    } else {
        start_scape();
    }
}

static void select_item(int idx)
{
    int count = s_mode == SM_RADIO ? RADIO_COUNT : SC_COUNT;
    s_sel = (idx % count + count) % count;
    if (s_mode == SM_SCAPE && s_sc_on) {
        s_sc_mode = s_sel;
    }
    ui_invalidate();
}

static void switch_mode(void)
{
    stop_all();
    s_mode = s_mode == SM_RADIO ? SM_SCAPE : SM_RADIO;
    s_sel  = 0;
    sfx_click();
    ui_invalidate();
}

/* --- vector radio face ---------------------------------------------------- */

/* Warm vintage-radio palette for drawn art (body, dial, knobs). */
#define RC_CASE   AK_PAL_RGB(0xE8, 0xD9, 0xB8)
#define RC_HI     AK_PAL_RGB(0xF6, 0xEE, 0xD8)
#define RC_LO     AK_PAL_RGB(0xA8, 0x8F, 0x6A)
#define RC_GRILLE AK_PAL_RGB(0x2B, 0x26, 0x20)
#define RC_RING   AK_PAL_RGB(0x7A, 0x69, 0x50)
#define RC_DIAL   AK_PAL_RGB(0x1A, 0x17, 0x12)
#define RC_TICK   AK_PAL_RGB(0xC9, 0xB6, 0x93)
#define RC_NEEDLE AK_PAL_RGB(0xF2, 0x5C, 0x36)
#define RC_AMBER  AK_PAL_RGB(0xF2, 0xC4, 0x6A)
#define RC_KNOB   AK_PAL_RGB(0x8A, 0x6B, 0x49)
#define RC_KEY    AK_PAL_RGB(0xC8, 0x45, 0x2B)
#define RC_DARK   AK_PAL_RGB(0x4A, 0x3A, 0x28)
#define RC_ERRDK  AK_PAL_RGB(0xC0, 0x2A, 0x1E)

#define RC_X   10
#define RC_Y   27
#define RC_W   300
#define RC_H   186
#define DIAL_X 168
#define DIAL_Y 36
#define DIAL_W 130
#define DIAL_H 60
#define SPK_X  97
#define SPK_Y  111
#define SPK_R  54

static void rrect(int x, int y, int w, int h, int r, uint16_t c)
{
    ui_fill(x + r, y, w - 2 * r, h, c);
    ui_fill(x, y + r, r, h - 2 * r, c);
    ui_fill(x + w - r, y + r, r, h - 2 * r, c);
    ui_circle(x + r, y + r, r, true, c);
    ui_circle(x + w - r - 1, y + r, r, true, c);
    ui_circle(x + r, y + h - r - 1, r, true, c);
    ui_circle(x + w - r - 1, y + h - r - 1, r, true, c);
}

static void plot_line(int x0, int y0, int x1, int y1, uint16_t c)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    for (;;) {
        ui_fill(x0, y0, 1, 1, c);
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
}

static bool playing_led(uint16_t *color)
{
    if (s_mode == SM_RADIO) {
        if (s_radio_ok) {
            *color = UI_OK;
            return true;
        }
        if (s_radio_on) {
            *color = UI_WARN;
            return true;
        }
        if (s_radio_err) {
            *color = UI_ERR;
            return true;
        }
    } else {
        if (s_sc_on) {
            *color = UI_OK;
            return true;
        }
        if (s_sc_err) {
            *color = UI_ERR;
            return true;
        }
    }
    *color = RC_RING;
    return false;
}

static void draw_dial_radio(void)
{
    ui_text_box(DIAL_X + 4, DIAL_Y + 2, 34, 14, "FM", RC_RING, RC_DIAL);

    const int tb = DIAL_Y + 52;
    ui_hline(DIAL_X + 4, tb + 1, DIAL_W - 8, RC_RING);
    for (int i = 0; i < 12; i++) {
        int x = DIAL_X + 9 + i * 10;
        int h = (i % 3 == 0) ? 9 : 5;
        ui_fill(x, tb - h, 1, h, RC_TICK);
    }

    int nx = DIAL_X + 9 + s_sel * 36;
    if (s_radio_ok && ((s_vis_ms >> 8) & 1U)) {
        nx += 1; /* faint tuning wobble while streaming */
    }
    ui_fill(nx, DIAL_Y + 18, 2, tb - (DIAL_Y + 18) + 4, RC_NEEDLE);
    ui_circle(nx + 1, DIAL_Y + 18, 2, true, RC_NEEDLE);
}

static void draw_dial_scape(void)
{
    ui_text_box(DIAL_X + 4, DIAL_Y + 2, 40, 14, "SCAPE", RC_RING, RC_DIAL);

    static const uint16_t wave_col[3] = {RC_NEEDLE, RC_AMBER, RC_TICK};
    int amp = s_sc_on ? 6 : 0;
    int p   = (int)(s_ph >> 4);
    for (int row = 0; row < 3; row++) {
        int base = DIAL_Y + 30 + row * 10;
        int px = DIAL_X + 8;
        int pt = (px + p + row * 11) & 31;
        int py = base + (pt < 16 ? pt - 8 : 24 - pt) * amp / 8;
        for (int x = px + 4; x <= DIAL_X + DIAL_W - 10; x += 4) {
            int t = (x + p + row * 11) & 31;
            int y = base + (t < 16 ? t - 8 : 24 - t) * amp / 8;
            plot_line(px, py, x, y, wave_col[row]);
            px = x;
            py = y;
        }
    }
}

static void draw_knob(int cx, int cy, int idx, const char *label)
{
    static const int8_t kdx[12] = {0, 5, 8, 9, 8, 5, 0, -5, -8, -9, -8, -5};
    static const int8_t kdy[12] = {-9, -8, -5, 0, 5, 8, 9, 8, 5, 0, -5, -8};

    ui_circle(cx, cy, 13, true, RC_KNOB);
    ui_circle(cx, cy, 13, false, RC_LO);
    ui_circle(cx, cy, 9, false, RC_HI);
    plot_line(cx, cy, cx + kdx[idx & 11], cy + kdy[idx & 11], RC_HI);
    ui_text_box(cx + 16, cy - 7, 40, 14, label, RC_DARK, RC_CASE);
}

static void draw(void)
{
    ui_title(L("声音"), s_mode == SM_RADIO ? L("网络台") : L("本地声景"));

    /* case + bevel + screws */
    rrect(RC_X, RC_Y, RC_W, RC_H, 12, RC_CASE);
    ui_hline(RC_X + 12, RC_Y + 2, RC_W - 24, RC_HI);
    ui_fill(RC_X + 2, RC_Y + 12, 2, RC_H - 24, RC_HI);
    ui_hline(RC_X + 12, RC_Y + RC_H - 4, RC_W - 24, RC_LO);
    ui_fill(RC_X + RC_W - 4, RC_Y + 12, 2, RC_H - 24, RC_LO);
    ui_circle(RC_X + 12, RC_Y + 12, 2, true, RC_LO);
    ui_circle(RC_X + RC_W - 13, RC_Y + 12, 2, true, RC_LO);
    ui_circle(RC_X + 12, RC_Y + RC_H - 13, 2, true, RC_LO);
    ui_circle(RC_X + RC_W - 13, RC_Y + RC_H - 13, 2, true, RC_LO);

    /* speaker grille */
    ui_circle(SPK_X, SPK_Y, SPK_R, true, RC_GRILLE);
    for (int r = SPK_R - 8; r >= 20; r -= 8) {
        ui_circle(SPK_X, SPK_Y, r, false, RC_RING);
    }
    ui_circle(SPK_X, SPK_Y, 12, false, RC_CASE);
    ui_circle(SPK_X, SPK_Y, 10, true, RC_KEY);

    /* tuning dial */
    ui_fill(DIAL_X, DIAL_Y, DIAL_W, DIAL_H, RC_DIAL);
    ui_frame(DIAL_X, DIAL_Y, DIAL_W, DIAL_H, RC_RING);
    if (s_mode == SM_RADIO) {
        draw_dial_radio();
    } else {
        draw_dial_scape();
    }

    /* display strip: status LED + station name */
    ui_fill(DIAL_X, 106, DIAL_W, 18, RC_DIAL);
    ui_frame(DIAL_X, 106, DIAL_W, 18, RC_RING);
    uint16_t led;
    (void)playing_led(&led);
    ui_circle(DIAL_X + 10, 115, 3, true, led);
    ui_text_box(DIAL_X + 16, 106, DIAL_W - 20, 18,
                s_mode == SM_RADIO ? STATIONS[s_sel].name : L(SCAPE_NAMES[s_sel]), RC_AMBER, RC_DIAL);

    /* preset keys */
    int count = s_mode == SM_RADIO ? RADIO_COUNT : SC_COUNT;
    for (int i = 0; i < count; i++) {
        int  kx  = DIAL_X + i * 33;
        bool sel = i == s_sel;
        char nb[4];
        ui_fill(kx, 127, 29, 16, sel ? RC_KEY : RC_DIAL);
        ui_frame(kx, 127, 29, 16, sel ? RC_KEY : RC_RING);
        snprintf(nb, sizeof(nb), "%d", i + 1);
        ui_text_center_box(kx, 127, 29, 16, nb, sel ? UI_WHITE : RC_TICK, sel ? RC_KEY : RC_DIAL);
    }

    /* VU meter */
    ui_fill(DIAL_X, 147, DIAL_W, 50, RC_DIAL);
    ui_frame(DIAL_X, 147, DIAL_W, 50, RC_RING);
    for (int i = 0; i < 7; i++) {
        int      bh  = 4 + (int)s_lvl[i];
        uint16_t col = s_lvl[i] > 26 ? UI_ERR : RC_AMBER;
        ui_fill(DIAL_X + 13 + i * 15, 193 - bh, 8, bh, col);
    }

    /* status line under the meter */
    const char *status;
    uint16_t    scol;
    if (s_mode == SM_RADIO) {
        if (s_radio_ok) {
            status = L("播放中");
            scol   = RC_DARK;
        } else if (s_radio_on) {
            status = L("连接中…");
            scol   = RC_KEY;
        } else if (s_radio_err) {
            status = L("连接失败 需联网");
            scol   = RC_ERRDK;
        } else {
            status = L("已停止");
            scol   = RC_KNOB;
        }
    } else {
        if (s_sc_on) {
            status = L("播放中");
            scol   = RC_DARK;
        } else if (s_sc_err) {
            status = L("音频不可用");
            scol   = RC_ERRDK;
        } else {
            status = L("已停止");
            scol   = RC_KNOB;
        }
    }
    ui_text_center_box(DIAL_X, 198, DIAL_W, 13, status, scol, RC_CASE);

    /* knobs */
    int vol_idx = ((int)voice_get_volume() * 11 + 50) / 100;
    draw_knob(52, 186, vol_idx > 11 ? 11 : vol_idx, "VOL");
    draw_knob(110, 186, s_sel * 3, "TUNE");

    ui_hints(L("K1播放 旋转选 K4模式"), L("K5停止"));
}

static void sync_state(void)
{
    if (s_mode != SM_RADIO || !s_radio_on) {
        return;
    }
    bool actual = ai_audio_player_is_playing() != 0;
    if (actual) {
        s_radio_ok = true;
        return;
    }
    if (s_radio_ok) {
        s_radio_on = false;
        s_radio_ok = false;
        leds_off();
        ui_invalidate();
        return;
    }
    if (tal_system_get_millisecond() - s_radio_start_ms > 8000U) {
        s_radio_on  = false;
        s_radio_err = true;
        leds_off();
        ui_invalidate();
    }
}

static void tick(uint32_t now_ms)
{
    sync_state();
    if (!playing()) {
        return;
    }
    if (now_ms - s_vis_ms < 120U) {
        return;
    }
    s_vis_ms = now_ms;
    s_hue    = (uint8_t)((s_hue + 2) % AK_LEDS_HUE_STEPS);
    for (int i = 0; i < 7; i++) {
        uint8_t target = (uint8_t)(rnd() % 33u);
        s_lvl[i] = (uint8_t)((s_lvl[i] * 2u + target) / 3u);
        if (ak_leds_available()) {
            ak_leds_set_hue((uint32_t)i, (s_hue + (uint32_t)i * 3u) % AK_LEDS_HUE_STEPS,
                            8 + (uint32_t)s_lvl[i]);
        }
    }
    if (ak_leds_available()) {
        (void)ak_leds_show();
    }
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
        toggle_play();
        if (!playing()) {
            sfx_click();
        }
        break;
    case 2:
        select_item(s_sel - 1);
        if (!playing()) {
            sfx_click();
        }
        break;
    case 3:
        select_item(s_sel + 1);
        if (!playing()) {
            sfx_click();
        }
        break;
    case 4:
        switch_mode();
        break;
    case 5:
        stop_all();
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
    select_item(s_sel + (detents > 0 ? 1 : -1));
    if (!playing()) {
        sfx_click();
    }
}

static void encoder_click(void)
{
    toggle_play();
}

static void enter(void)
{
    s_radio_err = false;
    s_sc_err    = false;
    ui_invalidate();
}

static void leave(void)
{
    stop_all();
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (strstr(text, "停止") != NULL || strstr(text, "暂停") != NULL || strstr(text, "安静") != NULL) {
        stop_all();
        return;
    }
    if (strstr(text, "上一个") != NULL || strstr(text, "上一首") != NULL) {
        select_item(s_sel - 1);
        return;
    }
    if (strstr(text, "下一个") != NULL || strstr(text, "下一首") != NULL) {
        select_item(s_sel + 1);
        return;
    }
    if (strstr(text, "雨") != NULL) {
        s_mode = SM_SCAPE;
        s_sel  = SC_RAIN;
        start_scape();
        return;
    }
    if (strstr(text, "海浪") != NULL || strstr(text, "海") != NULL) {
        s_mode = SM_SCAPE;
        s_sel  = SC_WAVE;
        start_scape();
        return;
    }
    if (strstr(text, "火") != NULL || strstr(text, "炉") != NULL) {
        s_mode = SM_SCAPE;
        s_sel  = SC_FIRE;
        start_scape();
        return;
    }
    if (strstr(text, "白噪") != NULL || strstr(text, "噪声") != NULL) {
        s_mode = SM_SCAPE;
        s_sel  = SC_NOISE;
        start_scape();
        return;
    }
    if (strstr(text, "播放") != NULL || strstr(text, "音乐") != NULL || strstr(text, "电台") != NULL) {
        if (!playing()) {
            toggle_play();
        }
    }
}

const mini_app_t sounds_app = {
    .id            = "sounds",
    .name          = "声音",
    .hint_l        = "K1播放 旋转选 K4模式",
    .hint_r        = "K5停止",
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
