/**
 * @file voice.h
 * @brief Cloud voice (Tuya ai_chat HOLD) + on-device MCP tools.
 */

#ifndef MA_VOICE_H
#define MA_VOICE_H

#include <stdbool.h>
#include <stdint.h>

#include "tuya_cloud_types.h"

typedef struct {
    char    asr[160];
    char    reply[320];
    bool    reply_done;
    bool    error;
} voice_events_t;

void voice_init(void);

/** Human-readable cloud state for the launcher footer. */
const char *voice_state_str(void);

bool voice_ready(void);
bool voice_ptt_active(void);
void voice_ptt_start(void);
void voice_ptt_stop(void);
void voice_set_volume(uint8_t v);
uint8_t voice_get_volume(void);

/** Device identity for the Settings app. `pid` is the build-time product ID;
 *  `uid`/`key` are masked (never the raw secret). Empty strings when absent. */
typedef struct {
    const char *pid;
    const char *uid;
    const char *key;
    bool        licensed;
} voice_ident_t;
void voice_ident_get(voice_ident_t *out);

/**
 * UI thread: copy the latest ASR/reply state when it changed since
 * `*seen_seq` (updated in place). Returns false when nothing is new.
 */
bool voice_poll(voice_events_t *out, uint32_t *seen_seq);

/** Floating conversation bubble (drawn above the app frame). */
bool voice_bubble_active(uint32_t now_ms);
void voice_bubble_draw(uint32_t now_ms);
void voice_bubble_show_text(const char *text, bool is_error);

/** Register calendar/todo MCP tools; called after ai_mcp_init(). */
OPERATE_RET voice_mcp_register(void);

#endif /* MA_VOICE_H */
