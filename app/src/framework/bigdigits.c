/**
 * @file bigdigits.c
 * @brief Seven-segment style digits for timers and temperature readouts.
 */

#include "bigdigits.h"

#include "ui.h"

/* UTF-8 degree sign (0xC2 0xB0); a plain char literal would be multichar. */
#define DEG_HI 0xC2
#define DEG_LO 0xB0

/* segments: a b c d e f g -> bits 0..6 */
static const uint8_t SEG[10] = {
    0x3F, 0x06, 0x5B, 0x4F, 0x66, 0x6D, 0x7D, 0x07, 0x7F, 0x6F,
};

static int char_w(char c, int w)
{
    return c == ':' ? w / 3 : w;
}

static bool is_degree(const char *p)
{
    return (unsigned char)p[0] == DEG_HI && (unsigned char)p[1] == DEG_LO;
}

int bigdigits_width(const char *s, int w, int gap)
{
    int total = 0;
    const char *p = s;
    while (*p != '\0') {
        if (is_degree(p)) {
            total += w / 2;
            p += 2;
        } else {
            total += char_w(*p, w);
            p++;
        }
        if (*p != '\0') {
            total += gap;
        }
    }
    return total;
}

static void digit(int x, int y, int w, int h, int v, uint16_t fg)
{
    int t = w / 5;
    if (t < 3) {
        t = 3;
    }
    int mask = SEG[v];
    int mh = h / 2 - t / 2;
    if (mask & 0x01) { /* a */
        ui_fill(x + t, y, w - 2 * t, t, fg);
    }
    if (mask & 0x02) { /* b */
        ui_fill(x + w - t, y + t, t, mh, fg);
    }
    if (mask & 0x04) { /* c */
        ui_fill(x + w - t, y + h / 2 + t / 2, t, mh, fg);
    }
    if (mask & 0x08) { /* d */
        ui_fill(x + t, y + h - t, w - 2 * t, t, fg);
    }
    if (mask & 0x10) { /* e */
        ui_fill(x, y + h / 2 + t / 2, t, mh, fg);
    }
    if (mask & 0x20) { /* f */
        ui_fill(x, y + t, t, mh, fg);
    }
    if (mask & 0x40) { /* g */
        ui_fill(x + t, y + h / 2 - t / 2, w - 2 * t, t, fg);
    }
}

void bigdigits_draw(int x, int y, const char *s, int w, int h, int gap, uint16_t fg)
{
    int cx = x;
    const char *p = s;
    while (*p != '\0') {
        int cw;
        if (is_degree(p)) {
            ui_circle(cx + w / 4, y + w / 4, w / 4, true, fg);
            cw = w / 2;
            p += 2;
        } else {
            char c = *p;
            if (c >= '0' && c <= '9') {
                digit(cx, y, w, h, c - '0', fg);
            } else if (c == ':') {
                int dots = w / 4;
                ui_fill(cx + (w / 3 - dots) / 2, y + h / 3, dots, dots, fg);
                ui_fill(cx + (w / 3 - dots) / 2, y + h * 2 / 3, dots, dots, fg);
            } else if (c == '-') {
                ui_fill(cx + 1, y + h / 2 - w / 8, w - 2, w / 4, fg);
            }
            cw = char_w(c, w);
            p++;
        }
        if (*p != '\0') {
            cx += cw + gap;
        }
    }
}
