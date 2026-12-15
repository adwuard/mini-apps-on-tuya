/**
 * @file clockutil.c
 * @brief Date / time helpers. Civil-date conversions follow Hinnant's
 *        days_from_civil / civil_from_days.
 */

#include "clockutil.h"

#include <stdio.h>
#include <string.h>

#include "core_time_service.h"
#include "i18n.h"

static int      s_fallback_y, s_fallback_m, s_fallback_d;
static bool     s_fallback_ready;

static int days_from_civil(int y, int m, int d)
{
    y -= (m <= 2);
    int      era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (unsigned)((153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1);
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int)doe - 719468;
}

static void civil_from_days(int z, int *y, int *m, int *d)
{
    z += 719468;
    int      era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int      yy  = (int)yoe + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp  = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = yy + (*m <= 2);
}

static void fallback_parse(void)
{
    static const char months[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
    const char *date = __DATE__; /* "Nov 29 2026" */
    char        mon[4] = {date[0], date[1], date[2], 0};
    int         d = (date[4] == ' ' ? 0 : date[4] - '0') * 10 + (date[5] - '0');
    int         y = (date[7] - '0') * 1000 + (date[8] - '0') * 100 + (date[9] - '0') * 10 + (date[10] - '0');
    int         m = 1;
    for (int i = 0; i < 12; i++) {
        if (strncmp(mon, months + i * 3, 3) == 0) {
            m = i + 1;
            break;
        }
    }
    s_fallback_y     = y;
    s_fallback_m     = m;
    s_fallback_d     = d;
    s_fallback_ready = true;
}

void clock_now(int *y, int *m, int *d, int *wday, int *hh, int *mi)
{
    POSIX_TM_S tm;
    int        tz = 0;
    bool       ok = (core_time_get(&tm) == OPRT_OK);

    if (!ok || tm.tm_year + 1900 < 2025) {
        if (!s_fallback_ready) {
            fallback_parse();
        }
        *y    = s_fallback_y;
        *m    = s_fallback_m;
        *d    = s_fallback_d;
        *wday = clock_wday(*y, *m, *d);
        *hh   = 9;
        *mi   = 0;
        return;
    }

    (void)core_time_get_time_zone_seconds(&tz);
    TIME_T    t = core_time_mktime(&tm) + (TIME_T)tz;
    POSIX_TM_S local;
    if (core_time_gmtime_r(&t, &local) == NULL) {
        local = tm;
    }
    *y    = local.tm_year + 1900;
    *m    = local.tm_mon + 1;
    *d    = local.tm_mday;
    *wday = local.tm_wday;
    *hh   = local.tm_hour;
    *mi   = local.tm_min;
}

void clock_date_add(int *y, int *m, int *d, int delta)
{
    int z = days_from_civil(*y, *m, *d) + delta;
    civil_from_days(z, y, m, d);
}

int clock_wday(int y, int m, int d)
{
    int z = days_from_civil(y, m, d);
    /* 1970-01-01 was a Thursday (4). */
    int wd = (z + 4) % 7;
    return wd < 0 ? wd + 7 : wd;
}

bool clock_date_valid(int y, int m, int d)
{
    return y >= 2000 && y <= 2099 && m >= 1 && m <= 12 && d >= 1 && d <= clock_days_in_month(y, m);
}

bool clock_date_le(int y1, int m1, int d1, int y2, int m2, int d2)
{
    return days_from_civil(y1, m1, d1) <= days_from_civil(y2, m2, d2);
}

int clock_days_in_month(int y, int m)
{
    static const int days[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (m < 1 || m > 12) {
        return 30;
    }
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) {
        return 29;
    }
    return days[m - 1];
}

const char *clock_wday_cn(int wd)
{
    static const char *names[7] = {"日", "一", "二", "三", "四", "五", "六"};
    return names[(wd < 0 || wd > 6) ? 0 : wd];
}

const char *clock_wday_name(int wd)
{
    static const char *zh[7] = {"周日", "周一", "周二", "周三", "周四", "周五", "周六"};
    static const char *en[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    int i = (wd < 0 || wd > 6) ? 0 : wd;
    return ma_lang_get() == MA_LANG_EN ? en[i] : zh[i];
}

void clock_fmt_ym(char *buf, size_t cap, int y, int m)
{
    static const char *mon[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (ma_lang_get() == MA_LANG_EN) {
        snprintf(buf, cap, "%s %d", mon[(m < 1 || m > 12) ? 0 : m - 1], y);
    } else {
        snprintf(buf, cap, "%d年%d月", y, m);
    }
}

void clock_fmt_mdwd(char *buf, size_t cap, int m, int d, int wd)
{
    static const char *mon[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                  "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (ma_lang_get() == MA_LANG_EN) {
        snprintf(buf, cap, "%s %d %s", mon[(m < 1 || m > 12) ? 0 : m - 1], d, clock_wday_name(wd));
    } else {
        snprintf(buf, cap, "%d月%d日 %s", m, d, clock_wday_name(wd));
    }
}
