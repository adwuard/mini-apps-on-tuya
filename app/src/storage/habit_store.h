/**
 * @file habit_store.h
 * @brief Thread-safe habit tracker store (TAL KV backed, 7-day rolling mask).
 *
 * bit0 of the mask is "today"; each new local day shifts the mask left, so the
 * last seven days of check-ins are kept without storing per-day records.
 */

#ifndef MA_HABIT_STORE_H
#define MA_HABIT_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "tuya_cloud_types.h"

#define HABIT_MAX      8
#define HABIT_NAME_MAX 24

typedef struct {
    uint16_t id;
    uint8_t  mask;     /* bit0 = today, bit1 = yesterday, ... bit6 */
    uint16_t last_day; /* local day number the mask was rolled to */
    char     name[HABIT_NAME_MAX];
} habit_rec_t;

OPERATE_RET habit_init(void);

/** Monotonic change counter (UI refresh trigger). */
uint32_t habit_gen(void);

int  habit_count(void);
/** Copy habit at list position idx (0..count-1). */
bool habit_get(int idx, habit_rec_t *out);
/** Find by id (empty out on miss). */
bool habit_find(int id, habit_rec_t *out);

/** -1 when full or the name is empty. */
int  habit_add(const char *name);
bool habit_delete(int id);

bool habit_done_today(int id);
bool habit_day_done(int id, int days_ago); /* 0 = today */

/** Flip today's check-in; returns the new done state (false on error). */
bool habit_toggle_today(int id);
bool habit_set_today(int id, bool done);

/** Consecutive checked days ending today (or yesterday when today is still
 *  open, so a streak is not broken before the day is over). */
int habit_streak(int id);

int habit_undone_today(void);

#endif /* MA_HABIT_STORE_H */
