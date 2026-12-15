/**
 * @file event_store.h
 * @brief Thread-safe local store for calendar events and to-dos (TAL KV backed).
 *
 * Written by the UI thread and by on-device MCP tool callbacks (AI thread);
 * every accessor locks. store_gen() changes on each mutation so the UI knows
 * when to redraw.
 */

#ifndef MA_EVENT_STORE_H
#define MA_EVENT_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "tuya_cloud_types.h"

#define STORE_TITLE_MAX 48
#define STORE_MAX_CAL   40
#define STORE_MAX_TODO  40

#define STORE_F_DONE     0x01
#define STORE_F_HAS_TIME 0x02
#define STORE_F_HAS_DAY  0x04 /* todo has a due date */

typedef struct {
    uint16_t id;
    uint8_t  flags;
    int16_t  y;
    uint8_t  m;
    uint8_t  d;
    uint16_t start; /* minutes from midnight when STORE_F_HAS_TIME */
    char     title[STORE_TITLE_MAX];
} store_rec_t;

OPERATE_RET store_init(void);

/** Monotonic change counter (UI refresh trigger). */
uint32_t store_gen(void);

/* ---- calendar ---- */
int  store_cal_add(int y, int m, int d, int start_min, const char *title); /* -1 on error */
bool store_cal_update(int id, int y, int m, int d, int start_min, const char *title);
bool store_cal_delete(int id);
int  store_cal_list_day(int y, int m, int d, store_rec_t *out, int max);
int  store_cal_list_range(int y0, int m0, int d0, int y1, int m1, int d1, store_rec_t *out, int max);
int  store_cal_count_day(int y, int m, int d);
bool store_cal_find(int id, store_rec_t *out);

/* ---- to-do ---- */
#define STORE_TODO_ALL  0
#define STORE_TODO_OPEN 1
#define STORE_TODO_DONE 2
int  store_todo_add(const char *title, int y, int m, int d); /* y < 0 = no due date */
bool store_todo_set_done(int id, bool done);
bool store_todo_delete(int id);
int  store_todo_list(int filter, store_rec_t *out, int max);
bool store_todo_find(int id, store_rec_t *out);
int  store_todo_open_count(void);

#endif /* MA_EVENT_STORE_H */
