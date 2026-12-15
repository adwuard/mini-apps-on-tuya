/**
 * @file bigdigits.h
 * @brief Seven-segment style digits for timers and temperature readouts.
 */

#ifndef MA_BIGDIGITS_H
#define MA_BIGDIGITS_H

#include <stdint.h>

/** Total pixel width of `s` drawn with digit width `w` and gap `gap`. */
int bigdigits_width(const char *s, int w, int gap);

/** Draw "0-9", ':', '-', '°' and ' ' as filled segments with the top-left at
 *  (x, y). Caller clears the background first. */
void bigdigits_draw(int x, int y, const char *s, int w, int h, int gap, uint16_t fg);

#endif /* MA_BIGDIGITS_H */
