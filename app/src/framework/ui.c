/**
 * @file ui.c
 * @brief Shared drawing helpers on the ak_statuslcd framebuffer.
 */

#include "ui.h"

#include <string.h>

#include "ak_gfx.h"
#include "ak_statuslcd.h"
#include "ak_text.h"
#include "tal_api.h"

static volatile bool s_dirty = true;
static bool          s_ready;
static char          s_toast[72];
static uint32_t      s_toast_until;

void ui_init(void)
{
    s_ready = ak_statuslcd_ready();
}

bool ui_ready(void)
{
    return s_ready;
}

void ui_invalidate(void)
{
    s_dirty = true;
}

bool ui_dirty(void)
{
    return s_dirty;
}

void ui_frame_clear(void)
{
    s_dirty = false;
    if (s_ready) {
        ak_gfx_clear(UI_BG);
    }
}

void ui_flush(void)
{
    if (s_ready) {
        uint32_t t0 = tal_system_get_millisecond();
        ak_statuslcd_flush();
        uint32_t dt = (uint32_t)(tal_system_get_millisecond() - t0);
        if (dt > 150U) {
            PR_WARN("ui: flush blocked %ums", (unsigned)dt);
        }
    }
}

uint16_t ui_text_width(const char *s)
{
    if (s == NULL) {
        return 0;
    }
    return ak_text_width_n(s, strlen(s));
}

uint16_t ui_line_h(void)
{
    return ak_text_line_h();
}

/** Cell top for a text row whose 8 px row starts at y (ak_gfx_text takes the
 *  8 px row top; the UI font cell starts ak_text_dy() px above it). */
static int row_y(int y, int h)
{
    int top = (int)ak_text_vtop((uint16_t)y, (uint16_t)h);
    return top + (int)ak_text_dy();
}

void ui_text(int x, int y, const char *s, uint16_t fg, uint16_t bg)
{
    /* y is the desired cell top; ak_gfx_text takes the 8 px row top, which is
     * ak_text_dy() px below the cell top. */
    if (s_ready && s != NULL) {
        ak_gfx_text((uint16_t)x, (uint16_t)(y + (int)ak_text_dy()), s, fg, bg, 1);
    }
}

void ui_text_box(int x, int y, int w, int h, const char *s, uint16_t fg, uint16_t bg)
{
    (void)w;
    if (s_ready && s != NULL) {
        ak_gfx_text((uint16_t)x, (uint16_t)row_y(y, h), s, fg, bg, 1);
    }
}

void ui_text_center(int y, const char *s, uint16_t fg, uint16_t bg)
{
    int w = ui_text_width(s);
    ui_text((UI_W - w) / 2, y, s, fg, bg);
}

void ui_text_center_box(int x, int y, int w, int h, const char *s, uint16_t fg, uint16_t bg)
{
    int tw = ui_text_width(s);
    int cell_top = (int)ak_text_vtop((uint16_t)y, (uint16_t)h);
    ui_text(x + (w - tw) / 2, cell_top, s, fg, bg);
}

void ui_fill(int x, int y, int w, int h, uint16_t color)
{
    if (!s_ready || w <= 0 || h <= 0) {
        return;
    }
    ak_gfx_fill_rect((uint16_t)x, (uint16_t)y, (uint16_t)w, (uint16_t)h, color);
}

void ui_frame(int x, int y, int w, int h, uint16_t color)
{
    if (!s_ready || w <= 0 || h <= 0) {
        return;
    }
    ui_fill(x, y, w, 1, color);
    ui_fill(x, y + h - 1, w, 1, color);
    ui_fill(x, y, 1, h, color);
    ui_fill(x + w - 1, y, 1, h, color);
}

void ui_panel(int x, int y, int w, int h, uint16_t border)
{
    ui_fill(x, y, w, h, UI_PANEL);
    ui_frame(x, y, w, h, border);
}

void ui_hline(int x, int y, int w, uint16_t color)
{
    ui_fill(x, y, w, 1, color);
}

void ui_circle(int cx, int cy, int r, bool filled, uint16_t color)
{
    if (!s_ready || r <= 0) {
        return;
    }
    int x = r;
    int y = 0;
    int err = 1 - r;
    while (x >= y) {
        if (filled) {
            ui_hline(cx - x, cy + y, 2 * x + 1, color);
            ui_hline(cx - x, cy - y, 2 * x + 1, color);
            ui_hline(cx - y, cy + x, 2 * y + 1, color);
            ui_hline(cx - y, cy - x, 2 * y + 1, color);
        } else {
            ui_fill(cx + x, cy + y, 1, 1, color);
            ui_fill(cx - x, cy + y, 1, 1, color);
            ui_fill(cx + x, cy - y, 1, 1, color);
            ui_fill(cx - x, cy - y, 1, 1, color);
            ui_fill(cx + y, cy + x, 1, 1, color);
            ui_fill(cx - y, cy + x, 1, 1, color);
            ui_fill(cx + y, cy - x, 1, 1, color);
            ui_fill(cx - y, cy - x, 1, 1, color);
        }
        y++;
        if (err < 0) {
            err += 2 * y + 1;
        } else {
            x--;
            err += 2 * (y - x) + 1;
        }
    }
}

void ui_title(const char *title, const char *right)
{
    ui_fill(0, 0, UI_W, UI_TOP_H, UI_BG);
    ui_text_box(8, 0, UI_W / 2, UI_TOP_H, title, UI_TEXT, UI_BG);
    if (right != NULL) {
        int w = ui_text_width(right);
        ui_text_box(UI_W - w - 8, 0, w, UI_TOP_H, right, UI_ACCENT, UI_BG);
    }
    ui_hline(0, UI_TOP_H - 2, UI_W, UI_ACCENT_DEEP);
    ui_hline(0, UI_TOP_H - 1, UI_W, UI_ACCENT);
}

void ui_hints(const char *left, const char *right)
{
    int y = UI_H - UI_BOT_H;
    ui_fill(0, y, UI_W, UI_BOT_H, UI_BG);
    ui_hline(0, y, UI_W, UI_RULE);
    if (left != NULL) {
        ui_text_box(6, y + 1, UI_W / 2, UI_BOT_H - 2, left, UI_DIM, UI_BG);
    }
    if (right != NULL) {
        int w = ui_text_width(right);
        ui_text_box(UI_W - w - 6, y + 1, w, UI_BOT_H - 2, right, UI_DIM, UI_BG);
    }
}

void ui_dialog(int x, int y, int w, int h, const char *title)
{
    ui_fill(x, y, w, h, UI_PANEL);
    ui_frame(x, y, w, h, UI_ACCENT);
    if (title != NULL) {
        ui_text_center_box(x, y + 2, w, 20, title, UI_WHITE, UI_PANEL);
    }
    ui_hline(x + 1, y + 22, w - 2, UI_ACCENT_DEEP);
    ui_hline(x + 1, y + 23, w - 2, UI_ACCENT);
}

void ui_button(int x, int y, int w, int h, const char *label, bool selected)
{
    ui_fill(x, y, w, h, selected ? UI_SEL : UI_DEEP);
    ui_frame(x, y, w, h, selected ? UI_ACCENT : UI_RULE);
    ui_text_center_box(x, y, w, h, label, selected ? UI_WHITE : UI_TEXT, selected ? UI_SEL : UI_DEEP);
}

void ui_backdrop_dim(void)
{
    if (!s_ready) {
        return;
    }
    for (int y = 1; y < UI_H; y += 2) {
        ui_hline(0, y, UI_W, UI_BG);
    }
}

void ui_toast(const char *msg, uint32_t now_ms)
{
    if (msg == NULL) {
        return;
    }
    strncpy(s_toast, msg, sizeof(s_toast) - 1);
    s_toast[sizeof(s_toast) - 1] = '\0';
    s_toast_until = now_ms + 2500U;
    ui_invalidate();
}

bool ui_toast_active(uint32_t now_ms)
{
    return s_toast[0] != '\0' && (int32_t)(now_ms - s_toast_until) < 0;
}

#define TOAST_HOLD_MS 2500U
#define TOAST_SLIDE_MS 120U

static uint32_t toast_since(uint32_t now, uint32_t start)
{
    int32_t d = (int32_t)(now - start);
    return d < 0 ? 0U : (uint32_t)d;
}

bool ui_toast_animating(uint32_t now_ms)
{
    if (!ui_toast_active(now_ms)) {
        return false;
    }
    uint32_t start = s_toast_until - TOAST_HOLD_MS;
    uint32_t age   = toast_since(now_ms, start);
    uint32_t left  = s_toast_until - now_ms;
    return age < TOAST_SLIDE_MS || left < TOAST_SLIDE_MS;
}

bool ui_toast_draw(uint32_t now_ms)
{
    if (!ui_toast_active(now_ms)) {
        return false;
    }
    int tw = ui_text_width(s_toast);
    int w  = tw + 28;
    if (w > UI_W - 16) {
        w = UI_W - 16;
    }
    int x = (UI_W - w) / 2;
    int y = UI_H - UI_BOT_H - 34;

    uint32_t start = s_toast_until - TOAST_HOLD_MS;
    uint32_t age   = toast_since(now_ms, start);
    uint32_t left  = s_toast_until - now_ms;
    int      dy    = 0;
    if (age < TOAST_SLIDE_MS) {
        dy = (int)(TOAST_SLIDE_MS - age) * 8 / (int)TOAST_SLIDE_MS;
    } else if (left < TOAST_SLIDE_MS) {
        dy = (int)(TOAST_SLIDE_MS - left) * 8 / (int)TOAST_SLIDE_MS;
    }

    ui_fill(x, y + dy, w, 26, UI_PANEL);
    ui_frame(x, y + dy, w, 26, UI_ACCENT);
    ui_fill(x + 1, y + dy + 1, 3, 24, UI_ACCENT);
    ui_text_center_box(x + 4, y + dy, w - 6, 26, s_toast, UI_WHITE, UI_PANEL);
    return true;
}
