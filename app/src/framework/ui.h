/**
 * @file ui.h
 * @brief Shared drawing helpers for the Mini Apps firmware (320x240, RGB565).
 */

#ifndef MA_UI_H
#define MA_UI_H

#include <stdbool.h>
#include <stdint.h>

#include "ak_palette.h"

#define UI_W 320
#define UI_H 240
#define UI_TOP_H 22
#define UI_BOT_H 18
#define UI_BODY_Y UI_TOP_H
#define UI_BODY_H (UI_H - UI_TOP_H - UI_BOT_H)

/* Midnight-plum surfaces: violet-tinted near-black page, lifted card panels,
 * a recessed tone for insets (buttons inside dialogs), brand purple kept for
 * selection and emphasis only. */
#define UI_BG     AK_PAL_RGB(0x0B, 0x0A, 0x12)
#define UI_PANEL  AK_PAL_RGB(0x17, 0x14, 0x20)
#define UI_DEEP   AK_PAL_RGB(0x11, 0x0F, 0x19)
#define UI_SEL    AK_PAL_RGB(0x2A, 0x21, 0x42)
#define UI_TEXT   AK_PAL_RGB(0xF4, 0xF1, 0xFA)
#define UI_DIM    AK_PAL_RGB(0x9A, 0x93, 0xAB)
#define UI_ACCENT      AK_PAL_RGB(0xC6, 0xA0, 0xFF)
#define UI_ACCENT_DEEP AK_PAL_RGB(0x6F, 0x50, 0xC8)
#define UI_RULE   AK_PAL_RGB(0x2C, 0x26, 0x39)
#define UI_WARN   AK_FN_ORANGE
#define UI_ERR    AK_FN_RED
#define UI_OK     AK_FN_GREEN
#define UI_WHITE  AK_KIRO_WHITE
#define UI_BLACK  AK_KIRO_BLACK

void ui_init(void);
bool ui_ready(void);

/** Mark the frame dirty; the framework redraws and flushes it. */
void ui_invalidate(void);
bool ui_dirty(void);
/** Clear the whole frame to UI_BG (start of a redraw). */
void ui_frame_clear(void);
/** Enqueue the finished frame to the panel (async DMA). */
void ui_flush(void);

uint16_t ui_text_width(const char *s);
uint16_t ui_line_h(void);

/** Draw a string; y is the top of an 8 px text row (8x8-font convention). */
void ui_text(int x, int y, const char *s, uint16_t fg, uint16_t bg);
/** Vertically centre a string in the box x,y,w,h (left aligned, clipped). */
void ui_text_box(int x, int y, int w, int h, const char *s, uint16_t fg, uint16_t bg);
/** Horizontally centred on the full width. */
void ui_text_center(int y, const char *s, uint16_t fg, uint16_t bg);
void ui_text_center_box(int x, int y, int w, int h, const char *s, uint16_t fg, uint16_t bg);

void ui_fill(int x, int y, int w, int h, uint16_t color);
void ui_frame(int x, int y, int w, int h, uint16_t color);
void ui_panel(int x, int y, int w, int h, uint16_t border);
void ui_hline(int x, int y, int w, uint16_t color);
void ui_circle(int cx, int cy, int r, bool filled, uint16_t color);

void ui_title(const char *title, const char *right);
void ui_hints(const char *left, const char *right);
void ui_dialog(int x, int y, int w, int h, const char *title);
void ui_button(int x, int y, int w, int h, const char *label, bool selected);

/** CRT-style dim: every other scanline black. Used behind modal menus. */
void ui_backdrop_dim(void);

/** Show a short message for 2.5 s (drawn last, above the frame). */
void ui_toast(const char *msg, uint32_t now_ms);
/** Draw the toast if still alive; returns true when something was drawn. */
bool ui_toast_draw(uint32_t now_ms);
/** True while the toast should be visible. */
bool ui_toast_active(uint32_t now_ms);
/** True while the toast is sliding in or out (drive redraws at this time). */
bool ui_toast_animating(uint32_t now_ms);

#endif /* MA_UI_H */
