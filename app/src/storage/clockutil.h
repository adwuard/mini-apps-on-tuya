/**
 * @file clockutil.h
 * @brief Date / time helpers for the Mini Apps (local time, civil math).
 */

#ifndef MA_CLOCKUTIL_H
#define MA_CLOCKUTIL_H

#include <stdbool.h>

/** Local wall clock; falls back to the build date before the cloud syncs time. */
void clock_now(int *y, int *m, int *d, int *wday, int *hh, int *mi);

/** Add delta days in place (civil calendar, any month/year). */
void clock_date_add(int *y, int *m, int *d, int delta);

/** 0 = Sunday .. 6 = Saturday. */
int clock_wday(int y, int m, int d);

bool clock_date_valid(int y, int m, int d);

/** True when date a is on or before date b. */
bool clock_date_le(int y1, int m1, int d1, int y2, int m2, int d2);

int clock_days_in_month(int y, int m);

/** "日","一",...,"六" indexed by clock_wday(). */
const char *clock_wday_cn(int wd);

/** Localized short weekday: "周日".."周六" / "Sun".."Sat". */
const char *clock_wday_name(int wd);

/** Localized "2026年11月" / "Nov 2026". */
void clock_fmt_ym(char *buf, size_t cap, int y, int m);

/** Localized "11月29日 周六" / "Nov 29 Sat". */
void clock_fmt_mdwd(char *buf, size_t cap, int m, int d, int wd);

#endif /* MA_CLOCKUTIL_H */
