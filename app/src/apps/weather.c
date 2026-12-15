/**
 * @file weather.c
 * @brief Cloud weather page — worker thread fetches, UI draws a cached copy.
 *
 * tuya_weather_* is blocking atop HTTP and needs activation + network, so all
 * calls run on a private thread and the frame reads a mutex-guarded snapshot.
 */

#include <stdio.h>
#include <string.h>

#include "bigdigits.h"
#include "clockutil.h"
#include "i18n.h"
#include "mini_app.h"
#include "sfx.h"
#include "tal_api.h"
#include "tal_mutex.h"
#include "tuya_weather.h"
#include "ui.h"

#define WX_REFRESH_MS (10u * 60u * 1000u)
#define WX_RETRY_MS   (60u * 1000u)
#define WX_FC_DAYS    3

enum { WX_NONE = 0, WX_OK, WX_OFFLINE, WX_FAIL };
enum { WI_SUN = 0, WI_MOON, WI_PART, WI_CLOUD, WI_RAIN, WI_STORM, WI_SNOW, WI_FOG };

typedef struct {
    int      state;
    uint32_t at_ms;
    char     upd[8];
    char     city[24];
    int      weather, temp, humi, feels, mbar, uvi;
    int      high, low;
    int      fc_w[WX_FC_DAYS], fc_hi[WX_FC_DAYS], fc_lo[WX_FC_DAYS];
    int      aqi, pm25, pm10, qlevel;
    char     wind_dir[24];
    char     wind_speed[24];
} wx_t;

static wx_t         s_wx;
static MUTEX_HANDLE s_mtx;
static THREAD_HANDLE s_thread;
static volatile bool s_busy;
static volatile bool s_req;
static int  s_page;
static uint32_t s_anim_last;

static bool lock(void)
{
    return s_mtx != NULL && tal_mutex_lock(s_mtx) == OPRT_OK;
}

static void unlock(void)
{
    (void)tal_mutex_unlock(s_mtx);
}

static const char *wx_name(int code)
{
    if (code == 120 || code == 146 || code == 119) {
        return "晴";
    }
    if (code == 129 || code == 142) {
        return "多云";
    }
    if (code == 132) {
        return "阴";
    }
    if (code == 121 || code == 140) {
        return "雾";
    }
    if (code == 103 || code == 109 || code == 114 || code == 116 || code == 117) {
        return "沙尘";
    }
    if (code == 104 || code == 105 || code == 124 || code == 126 || code == 128 || code == 130 || code == 131 ||
        code == 138) {
        return "雪";
    }
    if (code == 102 || code == 110 || code == 136 || code == 143) {
        return "雷雨";
    }
    if (code == 101 || code == 107 || code == 118 || code == 125 || code == 134 || code == 141 || code == 144 ||
        code == 145) {
        return "大雨";
    }
    if (code == 111 || code == 112 || code == 122 || code == 123 || code == 139 || code == 108 || code == 113 ||
        code == 137) {
        return "小雨";
    }
    return "未知";
}

static int wx_icon(int code, bool night)
{
    if (code == 102 || code == 110 || code == 136 || code == 143) {
        return WI_STORM;
    }
    if (code == 104 || code == 105 || code == 124 || code == 126 || code == 128 || code == 130 || code == 131 ||
        code == 138) {
        return WI_SNOW;
    }
    if (code == 121 || code == 140) {
        return WI_FOG;
    }
    if (code == 101 || code == 107 || code == 108 || code == 111 || code == 112 || code == 113 || code == 118 ||
        code == 122 || code == 123 || code == 125 || code == 134 || code == 137 || code == 139 || code == 141 ||
        code == 144 || code == 145) {
        return WI_RAIN;
    }
    if (code == 120 || code == 146 || code == 119) {
        return night ? WI_MOON : WI_SUN;
    }
    if (code == 129) {
        return WI_PART;
    }
    return WI_CLOUD;
}

static void draw_sun(int cx, int cy, int r, uint16_t col)
{
    static const int dir[8][2] = {
        {1000, 0}, {707, 707}, {0, 1000}, {-707, 707}, {-1000, 0}, {-707, -707}, {0, -1000}, {707, -707},
    };
    ui_circle(cx, cy, r, true, col);
    for (int i = 0; i < 8; i++) {
        int px = cx + dir[i][0] * (r + 7) / 1000;
        int py = cy + dir[i][1] * (r + 7) / 1000;
        ui_fill(px - 1, py - 1, 3, 3, col);
    }
}

static void draw_cloud(int cx, int cy, int w, uint16_t col)
{
    int r = w / 4;
    ui_circle(cx - w / 4, cy, r, true, col);
    ui_circle(cx + w / 5, cy - w / 10, r + w / 14, true, col);
    ui_circle(cx + w / 3, cy, r - w / 24 > 2 ? r - w / 24 : 2, true, col);
    ui_fill(cx - w / 2, cy, w, w / 4 + 1, col);
}

static void draw_wx_icon(int cx, int cy, int w, int icon, uint32_t phase)
{
    const uint16_t sun_c   = AK_PAL_RGB(0xF2, 0xC0, 0x3C);
    const uint16_t moon_c  = AK_PAL_RGB(0xD4, 0xDA, 0xE8);
    const uint16_t cloud_c = AK_PAL_RGB(0xB6, 0xBF, 0xCC);
    const uint16_t dark_c  = AK_PAL_RGB(0x88, 0x92, 0xA4);
    const uint16_t rain_c  = AK_PAL_RGB(0x4A, 0x9B, 0xE8);

    switch (icon) {
    case WI_SUN:
        draw_sun(cx, cy, w / 4, sun_c);
        break;
    case WI_MOON:
        ui_circle(cx, cy, w / 4, true, moon_c);
        ui_circle(cx + w / 7, cy - w / 9, w / 4, true, UI_BG);
        break;
    case WI_PART:
        draw_sun(cx - w / 5, cy - w / 5, w / 6, sun_c);
        draw_cloud(cx + w / 10, cy + w / 10, w * 3 / 4, cloud_c);
        break;
    case WI_CLOUD:
        draw_cloud(cx, cy - w / 12, w * 3 / 4, cloud_c);
        draw_cloud(cx + w / 12, cy + w / 8, w * 2 / 3, dark_c);
        break;
    case WI_RAIN: {
        draw_cloud(cx, cy - w / 4, w * 3 / 4, cloud_c);
        int y0 = cy + w / 10;
        for (int i = 0; i < 3; i++) {
            int off = (int)((phase + (uint32_t)i * 5u) % 13u);
            ui_fill(cx - w / 3 + i * (w / 3) + off / 3, y0 + off, 2, 6, rain_c);
        }
        break;
    }
    case WI_STORM: {
        draw_cloud(cx, cy - w / 4, w * 3 / 4, dark_c);
        int y0 = cy + w / 12;
        ui_fill(cx - 1, y0, 6, 7, sun_c);
        ui_fill(cx - 5, y0 + 6, 7, 4, sun_c);
        ui_fill(cx - 5, y0 + 9, 5, 6, sun_c);
        break;
    }
    case WI_SNOW: {
        draw_cloud(cx, cy - w / 4, w * 3 / 4, cloud_c);
        int y0 = cy + w / 10;
        for (int i = 0; i < 3; i++) {
            int off = (int)((phase + (uint32_t)i * 4u) % 13u);
            ui_circle(cx - w / 3 + i * (w / 3), y0 + off, 1, true, UI_WHITE);
        }
        break;
    }
    default: /* WI_FOG */
        draw_cloud(cx, cy - w / 4, w * 3 / 4, cloud_c);
        for (int i = 0; i < 3; i++) {
            ui_fill(cx - w / 3 + (i & 1) * 4, cy + w / 10 + i * 6, w / 2, 2, dark_c);
        }
        break;
    }
}

static void fetch_weather(void)
{
    wx_t w;
    memset(&w, 0, sizeof(w));

    if (!tuya_weather_allow_update()) {
        w.state = WX_OFFLINE;
    } else {
        WEATHER_CURRENT_CONDITIONS_T cur;
        memset(&cur, 0, sizeof(cur));
        OPERATE_RET rt = tuya_weather_get_current_conditions(&cur);
        if (rt != OPRT_OK) {
            PR_WARN("weather: current failed %d", rt);
            w.state = WX_FAIL;
        } else {
            w.state   = WX_OK;
            w.weather = cur.weather;
            w.temp    = cur.temp;
            w.humi    = cur.humi;
            w.feels   = cur.real_feel;
            w.mbar    = cur.mbar;
            w.uvi     = cur.uvi;

            int hi = 0, lo = 0;
            if (tuya_weather_get_today_high_low_temp(&hi, &lo) == OPRT_OK) {
                w.high = hi;
                w.low  = lo;
            }

            WEATHER_FORECAST_CONDITIONS_T fc;
            memset(&fc, 0, sizeof(fc));
            int hi3[WX_FC_DAYS] = {0}, lo3[WX_FC_DAYS] = {0};
            if (tuya_weather_get_forecast_conditions(WX_FC_DAYS, &fc) == OPRT_OK &&
                tuya_weather_get_forecast_high_low_temp(WX_FC_DAYS, hi3, lo3) == OPRT_OK) {
                for (int i = 0; i < WX_FC_DAYS; i++) {
                    w.fc_w[i]  = fc.weather_v[i];
                    w.fc_hi[i] = hi3[i];
                    w.fc_lo[i] = lo3[i];
                }
            }

            WEATHER_CURRENT_AQI_T aqi;
            memset(&aqi, 0, sizeof(aqi));
            if (tuya_weather_get_current_aqi(&aqi) == OPRT_OK) {
                w.aqi    = aqi.aqi;
                w.pm25   = aqi.pm25;
                w.pm10   = aqi.pm10;
                w.qlevel = aqi.quality_level;
            }

            char wd[24] = {0}, ws[24] = {0};
            if (tuya_weather_get_current_wind(wd, sizeof(wd), ws, sizeof(ws)) == OPRT_OK) {
                strncpy(w.wind_dir, wd, sizeof(w.wind_dir) - 1);
                strncpy(w.wind_speed, ws, sizeof(w.wind_speed) - 1);
            }

            char prov[24] = {0}, city[24] = {0}, area[24] = {0};
            if (tuya_weather_get_city(prov, sizeof(prov), city, sizeof(city), area, sizeof(area)) == OPRT_OK) {
                const char *pick = area[0] ? area : (city[0] ? city : prov);
                strncpy(w.city, pick, sizeof(w.city) - 1);
            }
        }
    }

    int y, mo, d, wd, hh, mi;
    clock_now(&y, &mo, &d, &wd, &hh, &mi);
    snprintf(w.upd, sizeof(w.upd), "%02d:%02d", hh, mi);
    if (w.city[0] == '\0') {
        snprintf(w.city, sizeof(w.city), "%s", "本地");
    }

    if (lock()) {
        w.at_ms = tal_system_get_millisecond();
        s_wx = w;
        unlock();
    }
    ui_invalidate();
}

static void wx_thread(void *arg)
{
    (void)arg;
    for (;;) {
        if (s_req && !s_busy) {
            s_req  = false;
            s_busy = true;
            fetch_weather();
            s_busy = false;
        }
        tal_system_sleep(100);
    }
}

static void ensure_thread(void)
{
    if (s_thread != NULL) {
        return;
    }
    if (s_mtx == NULL && tal_mutex_create_init(&s_mtx) != OPRT_OK) {
        PR_ERR("weather: mutex create failed");
        return;
    }
    THREAD_CFG_T cfg = {
        .stackDepth = 10240,
        .priority   = THREAD_PRIO_1,
        .thrdname   = "ma_weather",
    };
    if (tal_thread_create_and_start(&s_thread, NULL, NULL, wx_thread, NULL, &cfg) != OPRT_OK) {
        PR_ERR("weather: thread create failed");
        s_thread = NULL;
    }
}

static void request_refresh(void)
{
    if (!s_busy) {
        s_req = true;
    }
}

static const char *aqi_word(int level)
{
    switch (level) {
    case 1:
        return "优";
    case 2:
        return "良";
    case 3:
        return "轻度污染";
    case 4:
        return "中度污染";
    case 5:
        return "重度污染";
    case 6:
        return "严重污染";
    default:
        return "--";
    }
}

static void draw_unavailable(const wx_t *w, bool busy)
{
    const int x = 40, y = 84, wd = 240, h = 84;
    ui_dialog(x, y, wd, h, L("天气"));
    const char *msg = L("云端未激活或未联网");
    uint16_t col = UI_WARN;
    if (busy) {
        msg = L("正在获取天气…");
        col = UI_TEXT;
    } else if (w->state == WX_FAIL) {
        msg = L("获取失败，按 K1 重试");
        col = UI_ERR;
    }
    ui_text_center_box(x, y + 26, wd, 18, msg, col, UI_PANEL);
    ui_text_center_box(x, y + 48, wd, 16, L("需要设备已激活并联网"), UI_DIM, UI_PANEL);
}

static void draw_page_now(const wx_t *w, uint32_t now, bool night)
{
    uint32_t phase = now / 90u;
    draw_wx_icon(78, 92, 88, wx_icon(w->weather, night), phase);

    char t[16];
    snprintf(t, sizeof(t), "%d°", w->temp);
    int tw = bigdigits_width(t, 24, 3);
    bigdigits_draw(148, 50, t, 24, 42, 3, UI_WHITE);

    ui_text_box(148, 98, 70, 18, L(wx_name(w->weather)), UI_ACCENT, UI_BG);
    if (tw > 0) {
        snprintf(t, sizeof(t), L("体感 %d°"), w->feels);
        ui_text_box(148, 122, 76, 16, t, UI_TEXT, UI_BG);
        snprintf(t, sizeof(t), L("湿度 %d%%"), w->humi);
        ui_text_box(148, 142, 76, 16, t, UI_TEXT, UI_BG);
    }

    ui_hline(216, 30, 96, UI_RULE);
    ui_text_box(220, 34, 92, 16, L("未来三天"), UI_ACCENT, UI_BG);
    static const char *dayname[WX_FC_DAYS] = {"今天", "明天", "后天"};
    for (int i = 0; i < WX_FC_DAYS; i++) {
        int y = 58 + i * 44;
        draw_wx_icon(232, y + 10, 26, wx_icon(w->fc_w[i], false), phase);
        ui_text_box(252, y - 2, 40, 16, L(dayname[i]), UI_TEXT, UI_BG);
        snprintf(t, sizeof(t), "%d°/%d°", w->fc_hi[i], w->fc_lo[i]);
        ui_text_box(252, y + 14, 60, 16, t, UI_DIM, UI_BG);
    }
}

static void draw_page_detail(const wx_t *w)
{
    char line[48];
    ui_fill(24, 30, 272, 182, UI_PANEL);
    ui_frame(24, 30, 272, 182, UI_RULE);
    ui_text_box(34, 36, 120, 18, L("环境详情"), UI_ACCENT, UI_PANEL);

    static const int row_y = 60, row_dy = 17;
    int r = 0;
    snprintf(line, sizeof(line), L("空气质量 %d %s"), w->aqi, L(aqi_word(w->qlevel)));
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), "PM2.5 %d   PM10 %d", w->pm25, w->pm10);
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("风向 %s"), w->wind_dir[0] ? w->wind_dir : "--");
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("风速 %s"), w->wind_speed[0] ? w->wind_speed : "--");
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("气压 %d hPa   紫外线 %d"), w->mbar, w->uvi);
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("湿度 %d%%   体感 %d°"), w->humi, w->feels);
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_TEXT, UI_PANEL);
    snprintf(line, sizeof(line), L("更新 %s"), w->upd);
    ui_text_box(40, row_y + row_dy * r++, 240, 16, line, UI_DIM, UI_PANEL);
}

static void draw(void)
{
    wx_t w;
    bool busy = s_busy;
    if (!lock()) {
        return;
    }
    w = s_wx;
    unlock();

    ui_title(L("天气"), busy ? L("更新中…") : L(w.city));

    if (w.state != WX_OK) {
        draw_unavailable(&w, busy);
    } else {
        int y, mo, d, wd, hh, mi;
        clock_now(&y, &mo, &d, &wd, &hh, &mi);
        bool night = hh < 6 || hh >= 18;
        uint32_t now = tal_system_get_millisecond();
        if (s_page == 0) {
            draw_page_now(&w, now, night);
        } else {
            draw_page_detail(&w);
        }
    }

    for (int i = 0; i < 2; i++) {
        ui_circle(157 + i * 10, 211, 2, i == s_page, i == s_page ? UI_ACCENT : UI_RULE);
    }

    ui_hints(L("K1刷新 旋转翻页"), L("K6长按说话"));
}

static void key(int k, ak_input_event_t ev, uint32_t held_ms)
{
    (void)held_ms;
    if (ev != AK_INPUT_EVENT_UP) {
        return;
    }
    if (k == 1) {
        if (s_busy) {
            ui_toast(L("正在获取…"), tal_system_get_millisecond());
        } else {
            request_refresh();
            sfx_click();
            ui_invalidate();
        }
    }
}

static void encoder(int32_t detents)
{
    if (detents == 0) {
        return;
    }
    s_page = (s_page + 1) % 2;
    sfx_click();
    ui_invalidate();
}

static void encoder_click(void)
{
    s_page = (s_page + 1) % 2;
    sfx_click();
    ui_invalidate();
}

static void tick(uint32_t now_ms)
{
    if (s_busy) {
        if (now_ms - s_anim_last > 400) {
            s_anim_last = now_ms;
            ui_invalidate();
        }
        return;
    }

    bool rain_anim = s_page == 0 && lock();
    if (rain_anim) {
        int ic = wx_icon(s_wx.weather, false);
        int state = s_wx.state;
        uint32_t at = s_wx.at_ms;
        unlock();
        rain_anim = state == WX_OK && (ic == WI_RAIN || ic == WI_SNOW || ic == WI_STORM);
        if (state == WX_OK && (int32_t)(now_ms - at) > (int32_t)WX_REFRESH_MS && !s_busy) {
            request_refresh();
        }
    }
    if (rain_anim && now_ms - s_anim_last > 140) {
        s_anim_last = now_ms;
        ui_invalidate();
    }
}

static void enter(void)
{
    ensure_thread();
    bool stale = true;
    if (lock()) {
        stale = s_wx.state != WX_OK || (int32_t)(tal_system_get_millisecond() - s_wx.at_ms) > (int32_t)WX_REFRESH_MS;
        unlock();
    }
    if (stale) {
        request_refresh();
    }
    ui_invalidate();
}

static void voice_text(const char *text)
{
    if (text == NULL) {
        return;
    }
    if (strstr(text, "刷新") != NULL || strstr(text, "更新") != NULL) {
        request_refresh();
        ui_invalidate();
    } else if (strstr(text, "详情") != NULL || strstr(text, "空气") != NULL) {
        s_page = 1;
        ui_invalidate();
    } else if (strstr(text, "预报") != NULL || strstr(text, "三天") != NULL) {
        s_page = 0;
        ui_invalidate();
    }
}

const mini_app_t weather_app = {
    .id            = "weather",
    .name          = "天气",
    .hint_l        = "K1刷新 旋转翻页",
    .hint_r        = "K6长按说话",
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
