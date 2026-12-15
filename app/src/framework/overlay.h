/**
 * @file overlay.h
 * @brief Global long-press-encoder menu (two levels + adjust).
 */

#ifndef MA_OVERLAY_H
#define MA_OVERLAY_H

#include <stdbool.h>
#include <stdint.h>

#include "ak_input_fsm.h"

void overlay_init(void);
void overlay_open(void);
/** Open the panel directly on its About page (the launcher About card). */
void overlay_open_about(void);
void overlay_close(void);
bool overlay_active(void);
void overlay_key(const char *id, ak_input_event_t ev);
void overlay_encoder(int32_t detents);
void overlay_draw(uint32_t now_ms);
/** True while the panel is still dropping in (drive redraws at this time). */
bool overlay_animating(uint32_t now_ms);

/** Shared panel brightness (20..100). set() applies immediately and marks the
 *  value dirty; commit() persists it to KV (call when leaving the adjust UI). */
uint8_t overlay_brightness(void);
void    overlay_brightness_set(uint8_t v);
void    overlay_brightness_commit(void);

#endif /* MA_OVERLAY_H */
