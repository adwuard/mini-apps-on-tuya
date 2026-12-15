/**
 * @file note_store.c
 * @brief Voice-note store on TAL KV (thread-safe, generation counter).
 */

#include "note_store.h"

#include <string.h>

#include "ak_kv.h"
#include "clockutil.h"
#include "tal_api.h"
#include "tal_mutex.h"

#define NOTE_KEY "ma.note"

#define DB_MAGIC 0x4D414E32U /* "MAN2" */
#define DB_VER   1U

typedef struct {
    uint32_t magic;
    uint16_t ver;
    uint16_t rec_size;
    uint16_t count;
    uint16_t next_id;
} db_hdr_t;

static note_rec_t   s_note[NOTE_MAX];
static int          s_n;
static uint16_t     s_next = 1;
static uint8_t      s_blob[sizeof(db_hdr_t) + sizeof(note_rec_t) * NOTE_MAX];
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

/** Copy text: control bytes dropped, UTF-8 cut on a char boundary. */
static void text_copy(char *dst, const char *src)
{
    size_t o = 0;
    if (src == NULL) {
        dst[0] = '\0';
        return;
    }
    for (size_t i = 0; src[i] != '\0' && o + 1 < NOTE_TEXT_MAX;) {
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
        if (o + 1 + seq >= NOTE_TEXT_MAX) {
            break;
        }
        memcpy(dst + o, src + i, 1 + seq);
        o += 1 + seq;
        i += 1 + seq;
    }
    dst[o] = '\0';
}

static void db_save(void)
{
    db_hdr_t hdr = {
        .magic    = DB_MAGIC,
        .ver      = DB_VER,
        .rec_size = sizeof(note_rec_t),
        .count    = (uint16_t)s_n,
        .next_id  = s_next,
    };
    memcpy(s_blob, &hdr, sizeof(hdr));
    if (s_n > 0) {
        memcpy(s_blob + sizeof(hdr), s_note, sizeof(note_rec_t) * (size_t)s_n);
    }
    OPERATE_RET rt = ak_kv_set(NOTE_KEY, s_blob, sizeof(hdr) + sizeof(note_rec_t) * (size_t)s_n);
    if (rt != OPRT_OK) {
        PR_WARN("note: save failed: %d", rt);
    }
}

static void db_load(void)
{
    uint8_t *buf = NULL;
    size_t   len = 0;

    s_n    = 0;
    s_next = 1;
    if (ak_kv_get(NOTE_KEY, &buf, &len) != OPRT_OK || buf == NULL) {
        return;
    }
    if (len < sizeof(db_hdr_t)) {
        ak_kv_free(buf);
        return;
    }
    db_hdr_t hdr;
    memcpy(&hdr, buf, sizeof(hdr));
    if (hdr.magic != DB_MAGIC || hdr.ver != DB_VER || hdr.rec_size != sizeof(note_rec_t) ||
        hdr.count > NOTE_MAX || len != sizeof(hdr) + sizeof(note_rec_t) * (size_t)hdr.count) {
        PR_WARN("note: invalid db (%u recs, %u bytes)", (unsigned)hdr.count, (unsigned)len);
        ak_kv_free(buf);
        return;
    }
    memcpy(s_note, buf + sizeof(hdr), sizeof(note_rec_t) * (size_t)hdr.count);
    s_n    = hdr.count;
    s_next = hdr.next_id == 0 ? (uint16_t)(hdr.count + 1) : hdr.next_id;
    ak_kv_free(buf);
}

OPERATE_RET note_init(void)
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
    db_load();
    s_ready = true;
    unlock();
    PR_NOTICE("note: %d notes", s_n);
    return OPRT_OK;
}

uint32_t note_gen(void)
{
    return s_gen;
}

int note_add(const char *text)
{
    int id = -1;
    if (!s_ready || text == NULL || text[0] == '\0' || !lock()) {
        return -1;
    }
    if (s_n < NOTE_MAX) {
        note_rec_t *r = &s_note[s_n];
        memset(r, 0, sizeof(*r));
        r->id = id = s_next++;
        int y, m, d, wd, hh, mi;
        clock_now(&y, &m, &d, &wd, &hh, &mi);
        r->y  = (uint16_t)(y < 0 ? 0 : y);
        r->m  = (uint8_t)m;
        r->d  = (uint8_t)d;
        r->hh = (uint8_t)hh;
        r->mi = (uint8_t)mi;
        text_copy(r->text, text);
        if (r->text[0] != '\0') {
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

bool note_delete(int id)
{
    bool ok = false;
    if (!s_ready || !lock()) {
        return false;
    }
    for (int i = 0; i < s_n; i++) {
        if (s_note[i].id == id) {
            memmove(&s_note[i], &s_note[i + 1], sizeof(note_rec_t) * (size_t)(s_n - i - 1));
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

int note_list(note_rec_t *out, int max)
{
    int n = 0;
    if (!s_ready || out == NULL || max <= 0 || !lock()) {
        return 0;
    }
    for (int i = s_n - 1; i >= 0 && n < max; i--) {
        out[n++] = s_note[i];
    }
    unlock();
    return n;
}

int note_count(void)
{
    int n = 0;
    if (!s_ready || !lock()) {
        return 0;
    }
    n = s_n;
    unlock();
    return n;
}
