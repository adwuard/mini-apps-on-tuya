/**
 * @file note_store.h
 * @brief Thread-safe voice-note store (TAL KV backed).
 *
 * Written by the UI thread and by on-device MCP tool callbacks (AI thread);
 * every accessor locks. note_gen() changes on each mutation.
 */

#ifndef MA_NOTE_STORE_H
#define MA_NOTE_STORE_H

#include <stdbool.h>
#include <stdint.h>

#include "tuya_cloud_types.h"

#define NOTE_TEXT_MAX 120
#define NOTE_MAX      30

typedef struct {
    uint16_t id;
    uint16_t y;
    uint8_t  m;
    uint8_t  d;
    uint8_t  hh;
    uint8_t  mi;
    char     text[NOTE_TEXT_MAX];
} note_rec_t;

OPERATE_RET note_init(void);

uint32_t note_gen(void);

/** Append a note stamped with the current local time; -1 when full/error. */
int note_add(const char *text);
bool note_delete(int id);
/** Newest first. Returns the count copied (<= max). */
int note_list(note_rec_t *out, int max);
int note_count(void);

#endif /* MA_NOTE_STORE_H */
