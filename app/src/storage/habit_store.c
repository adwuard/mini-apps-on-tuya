/**
 * @file habit_store.c
 * @brief Habit tracker on TAL KV: 7-day rolling mask, day roll on access.
 */

#include "habit_store.h"

#include <string.h>

#include "ak_kv.h"
#include "clockutil.h"
#include "tal_api.h"
#include "tal_mutex.h"

#define HABIT_KEY "ma.habit"

#define DB_MAGIC 0x4D414832U /* "MAH2" */
#define DB_VER   1U

typedef struct {
    uint32_t magic;
    uint16_t ver;
    uint16_t rec_size;
    uint16_t count;
    uint16_t next_id;
} db_hdr_t;

static habit_rec_t  s_habit[HABIT_MAX];
static int          s_n;
static uint16_t     s_next = 1;
static uint8_t      s_blob[sizeof(db_hdr_t) + sizeof(habit_rec_t) * HABIT_MAX];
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

/** Monotonic civil day number (year 0 .. 9999), no month-length tables. */
static uint16_t day_number(void)
{
    int y, m, d, wd, hh, mi;
    clock_now(&y, &m, &d, &wd, &hh, &mi);
    if (y < 0) {
        y = 0;
    }
    return (uint16_t)(y * 372 + m * 31 + d);
}

static void name_copy(char *dst, const char *src)
{
    size_t o = 0;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    for (size_t i = 0; src[i] != '\0' && o + 1 < HABIT_NAME_MAX;) {
        unsigned char c = (unsigned char)src[i];
        size_t        seq = (c < 0x80) ? 0 : ((c & 0xE0) == 0xC0) ? 1 : ((c & 0xF0) == 0xE0) ? 2
                                                                  : ((c & 0xF8) == 0xF0) ? 3
                                                                                         : 0;
        if (c < 0x20 || c == 0x7F) {
            i++;
            continue;
        }
        if (seq == 0 && c >= 0x80) {
            i++;
            continue;
        }
        if (o + 1 + seq >= HABIT_NAME_MAX) {
            break;
        }
        memcpy(dst + o, src + i, 1 + seq);
        o += 1 + seq;
        i += 1 + seq;
    }
    dst[o] = '\0';
}

/** Shift every mask to the current day. Returns true when anything changed. */
static bool roll_to_today(void)
{
    uint16_t           today = day_number();
    bool               moved = false;
    static const char *seed[] = {"喝水", "运动", "阅读"};

    for (int i = 0; i < s_n; i++) {
        int d = (int)today - (int)s_habit[i].last_day;
        if (d <= 0) {
            continue;
        }
        s_habit[i].mask     = d >= 7 ? 0 : (uint8_t)(s_habit[i].mask << d);
        s_habit[i].last_day = today;
        moved               = true;
    }

    if (s_n == 0) {
        for (size_t i = 0; i < sizeof(seed) / sizeof(seed[0]); i++) {
            habit_rec_t *r = &s_habit[s_n];
            memset(r, 0, sizeof(*r));
            r->id       = s_next++;
            r->last_day = today;
            name_copy(r->name, seed[i]);
            s_n++;
        }
        moved = true;
    }
    return moved;
}

static void db_save(void)
{
    db_hdr_t hdr = {
        .magic    = DB_MAGIC,
        .ver      = DB_VER,
        .rec_size = sizeof(habit_rec_t),
        .count    = (uint16_t)s_n,
        .next_id  = s_next,
    };
    memcpy(s_blob, &hdr, sizeof(hdr));
    if (s_n > 0) {
        memcpy(s_blob + sizeof(hdr), s_habit, sizeof(habit_rec_t) * (size_t)s_n);
    }
    OPERATE_RET rt = ak_kv_set(HABIT_KEY, s_blob, sizeof(hdr) + sizeof(habit_rec_t) * (size_t)s_n);
    if (rt != OPRT_OK) {
        PR_WARN("habit: save failed: %d", rt);
    }
}

static bool db_load(void)
{
    uint8_t *buf = NULL;
    size_t   len = 0;

    s_n    = 0;
    s_next = 1;
    if (ak_kv_get(HABIT_KEY, &buf, &len) != OPRT_OK || buf == NULL) {
        return false;
    }
    if (len < sizeof(db_hdr_t)) {
        ak_kv_free(buf);
        return false;
    }
    db_hdr_t hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != DB_MAGIC || hdr.ver != DB_VER || hdr.rec_size != sizeof(habit_rec_t) ||
        hdr.count > HABIT_MAX || len != sizeof(hdr) + sizeof(habit_rec_t) * (size_t)hdr.count) {
        PR_WARN("habit: invalid db (%u recs, %u bytes)", (unsigned)hdr.count, (unsigned)len);
        ak_kv_free(buf);
        return false;
    }
    memcpy(s_habit, buf + sizeof(hdr), sizeof(habit_rec_t) * (size_t)hdr.count);
    s_n    = hdr.count;
    s_next = hdr.next_id == 0 ? (uint16_t)(hdr.count + 1) : hdr.next_id;
    ak_kv_free(buf);
    return true;
}

OPERATE_RET habit_init(void)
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
    bool loaded = db_load();
    if (roll_to_today() || !loaded) {
        db_save();
    }
    s_ready = true;
    unlock();
    PR_NOTICE("habit: %d habits", s_n);
    return OPRT_OK;
}

uint32_t habit_gen(void)
{
    return s_gen;
}

int habit_count(void)
{
    int n = 0;
    if (!s_ready || !lock()) {
        return 0;
    }
    (void)roll_to_today();
    n = s_n;
    unlock();
    return n;
}

bool habit_get(int idx, habit_rec_t *out)
{
    bool ok = false;
    if (!s_ready || out == NULL || !lock()) {
        return false;
    }
    (void)roll_to_today();
    if (idx >= 0 && idx < s_n) {
        *out = s_habit[idx];
        ok   = true;
    }
    unlock();
    return ok;
}

bool habit_find(int id, habit_rec_t *out)
{
    bool ok = false;
    if (out == NULL) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    if (!s_ready || !lock()) {
        return false;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            *out = s_habit[i];
            ok   = true;
            break;
        }
    }
    unlock();
    return ok;
}

int habit_add(const char *name)
{
    int id = -1;
    if (!s_ready || name == NULL || name[0] == '\0' || !lock()) {
        return -1;
    }
    (void)roll_to_today();
    if (s_n < HABIT_MAX) {
        habit_rec_t *r = &s_habit[s_n];
        memset(r, 0, sizeof(*r));
        r->id       = id = s_next++;
        r->last_day = day_number();
        name_copy(r->name, name);
        if (r->name[0] != '\0') {
            s_n++;
            db_save();
            s_gen++;
        } else {
            id = -1;
        }
    }
    unlock();
    return id;
}

bool habit_delete(int id)
{
    bool ok = false;
    if (!s_ready || !lock()) {
        return false;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            memmove(&s_habit[i], &s_habit[i + 1], sizeof(habit_rec_t) * (size_t)(s_n - i - 1));
            s_n--;
            db_save();
            s_gen++;
            ok = true;
            break;
        }
    }
    unlock();
    return ok;
}

bool habit_done_today(int id)
{
    bool done = false;
    if (!s_ready || !lock()) {
        return false;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            done = (s_habit[i].mask & 0x01U) != 0;
            break;
        }
    }
    unlock();
    return done;
}

bool habit_day_done(int id, int days_ago)
{
    bool done = false;
    if (!s_ready || days_ago < 0 || days_ago > 6 || !lock()) {
        return false;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            done = (s_habit[i].mask & (uint8_t)(1U << days_ago)) != 0;
            break;
        }
    }
    unlock();
    return done;
}

bool habit_set_today(int id, bool done)
{
    bool new_state = false;
    if (!s_ready || !lock()) {
        return false;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            if (done) {
                s_habit[i].mask |= 0x01U;
            } else {
                s_habit[i].mask &= (uint8_t)~0x01U;
            }
            new_state = done;
            db_save();
            s_gen++;
            break;
        }
    }
    unlock();
    return new_state;
}

bool habit_toggle_today(int id)
{
    bool new_state = false;
    if (!s_ready || !lock()) {
        return false;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            s_habit[i].mask ^= 0x01U;
            new_state = (s_habit[i].mask & 0x01U) != 0;
            db_save();
            s_gen++;
            break;
        }
    }
    unlock();
    return new_state;
}

int habit_streak(int id)
{
    int streak = 0;
    if (!s_ready || !lock()) {
        return 0;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if (s_habit[i].id == id) {
            uint8_t mask = s_habit[i].mask;
            int     from = (mask & 0x01U) ? 0 : 1; /* today open: count from yesterday */
            for (int b = from; b < 7; b++) {
                if ((mask & (uint8_t)(1U << b)) == 0) {
                    break;
                }
                streak++;
            }
            break;
        }
    }
    unlock();
    return streak;
}

int habit_undone_today(void)
{
    int n = 0;
    if (!s_ready || !lock()) {
        return 0;
    }
    (void)roll_to_today();
    for (int i = 0; i < s_n; i++) {
        if ((s_habit[i].mask & 0x01U) == 0) {
            n++;
        }
    }
    unlock();
    return n;
}
