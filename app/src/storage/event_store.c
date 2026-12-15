/**
 * @file event_store.c
 * @brief Calendar / to-do store on TAL KV (thread-safe, generation counter).
 */

#include "event_store.h"

#include <stdlib.h>
#include <string.h>

#include "ak_kv.h"
#include "clockutil.h"
#include "tal_api.h"
#include "tal_mutex.h"

#define CAL_KEY  "ma.cal"
#define TODO_KEY "ma.todo"

#define DB_MAGIC 0x4D414331U /* "MAC1" */
#define DB_VER   1U

typedef struct {
    uint32_t magic;
    uint16_t ver;
    uint16_t rec_size;
    uint16_t count;
    uint16_t next_id;
} db_hdr_t;

static store_rec_t s_cal[STORE_MAX_CAL];
static int         s_cal_n;
static uint16_t    s_cal_next = 1;

static store_rec_t s_todo[STORE_MAX_TODO];
static int         s_todo_n;
static uint16_t    s_todo_next = 1;

static uint8_t      s_blob[sizeof(db_hdr_t) + sizeof(store_rec_t) * STORE_MAX_CAL];
static MUTEX_HANDLE s_mtx;
static uint32_t     s_gen;
static bool         s_ready;

static bool lock(void)
{
    return s_mtx != NULL && tal_mutex_lock(s_mtx) == OPRT_OK;
}

static void unlock(void)
{
    (void)tal_mutex_unlock(s_mtx);
}

/** Copy a user string: control bytes dropped, UTF-8 cut on a char boundary. */
static void title_copy(char *dst, const char *src)
{
    size_t o = 0;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    for (size_t i = 0; src[i] != '\0' && o + 1 < STORE_TITLE_MAX;) {
        unsigned char c = (unsigned char)src[i];
        size_t        seq = (c < 0x80) ? 0 : ((c & 0xE0) == 0xC0) ? 1 : ((c & 0xF0) == 0xE0) ? 2
                                                                  : ((c & 0xF8) == 0xF0) ? 3
                                                                                         : 0;
        if (c < 0x20 || c == 0x7F) {
            i++;
            continue;
        }
        if (seq == 0 && c >= 0x80) { /* stray continuation / invalid lead */
            i++;
            continue;
        }
        if (o + 1 + seq >= STORE_TITLE_MAX) {
            break;
        }
        memcpy(dst + o, src + i, 1 + seq);
        o += 1 + seq;
        i += 1 + seq;
    }
    dst[o] = '\0';
}

static void db_save(const char *key, const store_rec_t *rec, int n, uint16_t next_id)
{
    db_hdr_t hdr = {
        .magic    = DB_MAGIC,
        .ver      = DB_VER,
        .rec_size = sizeof(store_rec_t),
        .count    = (uint16_t)n,
        .next_id  = next_id,
    };
    memcpy(s_blob, &hdr, sizeof(hdr));
    if (n > 0) {
        memcpy(s_blob + sizeof(hdr), rec, sizeof(store_rec_t) * (size_t)n);
    }
    OPERATE_RET rt = ak_kv_set(key, s_blob, sizeof(hdr) + sizeof(store_rec_t) * (size_t)n);
    if (rt != OPRT_OK) {
        PR_WARN("store: save %s failed: %d", key, rt);
    }
}

static void db_load(const char *key, store_rec_t *rec, int max, int *n_out, uint16_t *next_out)
{
    uint8_t *buf = NULL;
    size_t   len = 0;

    *n_out    = 0;
    *next_out = 1;
    if (ak_kv_get(key, &buf, &len) != OPRT_OK || buf == NULL) {
        return;
    }
    if (len < sizeof(db_hdr_t)) {
        ak_kv_free(buf);
        return;
    }
    db_hdr_t hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != DB_MAGIC || hdr.ver != DB_VER || hdr.rec_size != sizeof(store_rec_t) ||
        hdr.count > max || len != sizeof(hdr) + sizeof(store_rec_t) * (size_t)hdr.count) {
        PR_WARN("store: %s invalid (%u recs, %u bytes)", key, (unsigned)hdr.count, (unsigned)len);
        ak_kv_free(buf);
        return;
    }
    memcpy(rec, buf + sizeof(hdr), sizeof(store_rec_t) * (size_t)hdr.count);
    *n_out    = hdr.count;
    *next_out = hdr.next_id == 0 ? (uint16_t)(hdr.count + 1) : hdr.next_id;
    ak_kv_free(buf);
}

OPERATE_RET store_init(void)
{
    if (s_ready) {
        return OPRT_OK;
    }
    if (s_mtx == NULL && tal_mutex_create_init(&s_mtx) != OPRT_OK) {
        return OPRT_MALLOC_FAILED;
    }
    if (!lock()) {
        return OPRT_COM_ERROR;
    }
    db_load(CAL_KEY, s_cal, STORE_MAX_CAL, &s_cal_n, &s_cal_next);
    db_load(TODO_KEY, s_todo, STORE_MAX_TODO, &s_todo_n, &s_todo_next);
    s_ready = true;
    unlock();
    PR_NOTICE("store: %d calendar events, %d todos", s_cal_n, s_todo_n);
    return OPRT_OK;
}

uint32_t store_gen(void)
{
    return s_gen;
}

static int cal_cmp(const void *a, const void *b)
{
    const store_rec_t *x = a;
    const store_rec_t *y = b;
    if (x->y != y->y) {
        return x->y - y->y;
    }
    if (x->m != y->m) {
        return x->m - y->m;
    }
    if (x->d != y->d) {
        return x->d - y->d;
    }
    if (x->start != y->start) {
        return x->start - y->start;
    }
    return x->id - y->id;
}

static int todo_cmp(const void *a, const void *b)
{
    const store_rec_t *x = a;
    const store_rec_t *y = b;
    int                xd = (x->flags & STORE_F_DONE) ? 1 : 0;
    int                yd = (y->flags & STORE_F_DONE) ? 1 : 0;
    if (xd != yd) {
        return xd - yd;
    }
    bool x_due = (x->flags & STORE_F_HAS_DAY) != 0;
    bool y_due = (y->flags & STORE_F_HAS_DAY) != 0;
    if (x_due != y_due) {
        return x_due ? -1 : 1;
    }
    if (x_due && cal_cmp(a, b) != 0) {
        return cal_cmp(a, b);
    }
    return x->id - y->id;
}

int store_cal_add(int y, int m, int d, int start_min, const char *title)
{
    int id = -1;
    if (!s_ready) {
        return -1;
    }
    if (!lock()) {
        return -1;
    }
    if (s_cal_n < STORE_MAX_CAL) {
        store_rec_t *r = &s_cal[s_cal_n];
        memset(r, 0, sizeof(*r));
        r->id = id = s_cal_next++;
        r->y  = (int16_t)(y < 0 ? 0 : y);
        r->m  = (uint8_t)m;
        r->d  = (uint8_t)d;
        if (start_min >= 0) {
            r->flags |= STORE_F_HAS_TIME;
            r->start = (uint16_t)start_min;
        }
        title_copy(r->title, title);
        s_cal_n++;
        db_save(CAL_KEY, s_cal, s_cal_n, s_cal_next);
        s_gen++;
    }
    unlock();
    return id;
}

bool store_cal_update(int id, int y, int m, int d, int start_min, const char *title)
{
    bool ok = false;
    if (!s_ready || !lock()) {
        return false;
    }
    for (int i = 0; i < s_cal_n; i++) {
        if (s_cal[i].id != id) {
            continue;
        }
        store_rec_t *r = &s_cal[i];
        if (y > 0 && m > 0 && d > 0) {
            r->y = (int16_t)y;
            r->m = (uint8_t)m;
            r->d = (uint8_t)d;
        }
        if (start_min >= 0) {
            r->flags |= STORE_F_HAS_TIME;
            r->start = (uint16_t)start_min;
        }
        if (title != NULL) {
            title_copy(r->title, title);
        }
        db_save(CAL_KEY, s_cal, s_cal_n, s_cal_next);
        s_gen++;
        ok = true;
        break;
    }
    unlock();
    return ok;
}

bool store_cal_delete(int id)
{
    bool ok = false;
    if (!s_ready || !lock()) {
        return false;
    }
    for (int i = 0; i < s_cal_n; i++) {
        if (s_cal[i].id == id) {
            memmove(&s_cal[i], &s_cal[i + 1], sizeof(store_rec_t) * (size_t)(s_cal_n - i - 1));
            s_cal_n--;
            db_save(CAL_KEY, s_cal, s_cal_n, s_cal_next);
            s_gen++;
            ok = true;
            break;
        }
    }
    unlock();
    return ok;
}

static int cal_filter(int y, int m, int d, store_rec_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < s_cal_n && n < max; i++) {
        if (s_cal[i].y == y && s_cal[i].m == m && s_cal[i].d == d) {
            out[n++] = s_cal[i];
        }
    }
    qsort(out, (size_t)n, sizeof(store_rec_t), cal_cmp);
    return n;
}

int store_cal_list_day(int y, int m, int d, store_rec_t *out, int max)
{
    int n = 0;
    if (!s_ready || out == NULL || max <= 0 || !lock()) {
        return 0;
    }
    n = cal_filter(y, m, d, out, max);
    unlock();
    return n;
}

int store_cal_count_day(int y, int m, int d)
{
    int n = 0;
    if (!s_ready || !lock()) {
        return 0;
    }
    for (int i = 0; i < s_cal_n; i++) {
        if (s_cal[i].y == y && s_cal[i].m == m && s_cal[i].d == d) {
            n++;
        }
    }
    unlock();
    return n;
}

int store_cal_list_range(int y0, int m0, int d0, int y1, int m1, int d1, store_rec_t *out, int max)
{
    static store_rec_t tmp[STORE_MAX_CAL];
    int                n = 0;
    if (!s_ready || out == NULL || max <= 0 || !lock()) {
        return 0;
    }
    for (int i = 0; i < s_cal_n; i++) {
        const store_rec_t *r = &s_cal[i];
        bool               after_start = (y0 <= 0) || !clock_date_le(r->y, r->m, r->d, y0, m0, d0) ||
                                         (r->y == y0 && r->m == m0 && r->d == d0);
        bool before_end = (y1 <= 0) || clock_date_le(r->y, r->m, r->d, y1, m1, d1);
        if (after_start && before_end) {
            tmp[n++] = *r;
        }
    }
    qsort(tmp, (size_t)n, sizeof(store_rec_t), cal_cmp);
    if (n > max) {
        n = max;
    }
    memcpy(out, tmp, sizeof(store_rec_t) * (size_t)n);
    unlock();
    return n;
}

bool store_cal_find(int id, store_rec_t *out)
{
    bool ok = false;
    if (!s_ready || out == NULL || !lock()) {
        return false;
    }
    for (int i = 0; i < s_cal_n; i++) {
        if (s_cal[i].id == id) {
            *out = s_cal[i];
            ok   = true;
            break;
        }
    }
    unlock();
    return ok;
}

int store_todo_add(const char *title, int y, int m, int d)
{
    int id = -1;
    if (!s_ready || !lock()) {
        return -1;
    }
    if (s_todo_n < STORE_MAX_TODO) {
        store_rec_t *r = &s_todo[s_todo_n];
        memset(r, 0, sizeof(*r));
        r->id = id = s_todo_next++;
        if (y > 0 && m > 0 && d > 0) {
            r->flags |= STORE_F_HAS_DAY;
            r->y = (int16_t)y;
            r->m = (uint8_t)m;
            r->d = (uint8_t)d;
        }
        title_copy(r->title, title);
        s_todo_n++;
        db_save(TODO_KEY, s_todo, s_todo_n, s_todo_next);
        s_gen++;
    }
    unlock();
    return id;
}

bool store_todo_set_done(int id, bool done)
{
    bool ok = false;
    if (!s_ready || !lock()) {
        return false;
    }
    for (int i = 0; i < s_todo_n; i++) {
        if (s_todo[i].id != id) {
            continue;
        }
        if (done) {
            s_todo[i].flags |= STORE_F_DONE;
        } else {
            s_todo[i].flags &= (uint8_t)~STORE_F_DONE;
        }
        db_save(TODO_KEY, s_todo, s_todo_n, s_todo_next);
        s_gen++;
        ok = true;
        break;
    }
    unlock();
    return ok;
}

bool store_todo_delete(int id)
{
    bool ok = false;
    if (!s_ready || !lock()) {
        return false;
    }
    for (int i = 0; i < s_todo_n; i++) {
        if (s_todo[i].id == id) {
            memmove(&s_todo[i], &s_todo[i + 1], sizeof(store_rec_t) * (size_t)(s_todo_n - i - 1));
            s_todo_n--;
            db_save(TODO_KEY, s_todo, s_todo_n, s_todo_next);
            s_gen++;
            ok = true;
            break;
        }
    }
    unlock();
    return ok;
}

int store_todo_list(int filter, store_rec_t *out, int max)
{
    static store_rec_t tmp[STORE_MAX_TODO];
    int                n = 0;
    if (!s_ready || out == NULL || max <= 0 || !lock()) {
        return 0;
    }
    for (int i = 0; i < s_todo_n; i++) {
        bool done = (s_todo[i].flags & STORE_F_DONE) != 0;
        if ((filter == STORE_TODO_OPEN && done) || (filter == STORE_TODO_DONE && !done)) {
            continue;
        }
        tmp[n++] = s_todo[i];
    }
    qsort(tmp, (size_t)n, sizeof(store_rec_t), todo_cmp);
    if (n > max) {
        n = max;
    }
    for (int i = 0; i < n; i++) {
        out[i] = tmp[i];
    }
    unlock();
    return n;
}

bool store_todo_find(int id, store_rec_t *out)
{
    bool ok = false;
    if (!s_ready || out == NULL || !lock()) {
        return false;
    }
    for (int i = 0; i < s_todo_n; i++) {
        if (s_todo[i].id == id) {
            *out = s_todo[i];
            ok   = true;
            break;
        }
    }
    unlock();
    return ok;
}

int store_todo_open_count(void)
{
    int n = 0;
    if (!s_ready || !lock()) {
        return 0;
    }
    for (int i = 0; i < s_todo_n; i++) {
        if ((s_todo[i].flags & STORE_F_DONE) == 0) {
            n++;
        }
    }
    unlock();
    return n;
}
