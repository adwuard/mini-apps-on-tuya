/**
 * @file sfx.h
 * @brief Tiny PCM chiptune sound effects for the Mini Apps (speaker).
 */

#ifndef MA_SFX_H
#define MA_SFX_H

void sfx_move(void);
void sfx_merge(void);
void sfx_win(void);
void sfx_over(void);
void sfx_click(void);
void sfx_alarm(void);

/** Short tick whose loudness follows a 0..100 level (volume-slider feedback). */
void sfx_tick(uint8_t level);

#endif /* MA_SFX_H */
