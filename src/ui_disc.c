/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "ui_disc.h"
#include "qr_mini.h"
#include "font_aa.h"

#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define W DISC_SCREEN_W
#define H DISC_SCREEN_H
#define CX 180.0f
#define CY 180.0f

#define RGB(r, g, b) (((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

/* Dual-theme palette struct: Glacier (default dark snow-blue) + Joy (warm playful) */
typedef struct {
    uint32_t bg_center;
    uint32_t bg_edge;
    uint32_t tick_maj;
    uint32_t tick_min;
    uint32_t track;
    uint32_t card;
    uint32_t card_hi;
    uint32_t border;
    uint32_t text;
    uint32_t muted;
    uint32_t dim;
    uint32_t primary;
    uint32_t primary_glow;
    uint32_t secondary;
    uint32_t secondary_glow;
    uint32_t ok;
    uint32_t ok_bg;
    uint32_t ok_text;
    uint32_t warn;
    uint32_t warn_bg;
    uint32_t err;
    uint32_t err_bg;
    uint32_t err_text;
    uint32_t qr_bg;
    uint32_t qr_fg;
} sd_pal_t;

static const sd_pal_t PAL_GLACIER = {
    .bg_center      = RGB(0x13, 0x16, 0x1C),
    .bg_edge        = RGB(0x0A, 0x0B, 0x0E),
    .tick_maj       = RGB(0x2A, 0x31, 0x3E),
    .tick_min       = RGB(0x19, 0x1D, 0x26),
    .track          = RGB(0x1B, 0x20, 0x2B),
    .card           = RGB(0x11, 0x13, 0x18),
    .card_hi        = RGB(0x17, 0x1E, 0x2A),
    .border         = RGB(0x25, 0x2C, 0x3A),
    .text           = RGB(0xF2, 0xF6, 0xFC),
    .muted          = RGB(0x8C, 0x96, 0xA8),
    .dim            = RGB(0x55, 0x5E, 0x70),
    .primary        = RGB(0xA7, 0xCC, 0xF5),
    .primary_glow   = RGB(0xE2, 0xF0, 0xFF),
    .secondary      = RGB(0x9A, 0xB4, 0xF8),
    .secondary_glow = RGB(0xD6, 0xE4, 0xFF),
    .ok             = RGB(0x34, 0xD3, 0x99),
    .ok_bg          = RGB(0x0D, 0x26, 0x20),
    .ok_text        = RGB(0x86, 0xEF, 0xAC),
    .warn           = RGB(0xFB, 0xBF, 0x24),
    .warn_bg        = RGB(0x29, 0x1F, 0x0D),
    .err            = RGB(0xF8, 0x71, 0x71),
    .err_bg         = RGB(0x2A, 0x14, 0x18),
    .err_text       = RGB(0xFE, 0xCA, 0xCA),
    .qr_bg          = RGB(0xF8, 0xFB, 0xFF),
    .qr_fg          = RGB(0x0A, 0x0B, 0x0E),
};

/* Theme 2: JOY — warm sunrise cream, coral-pop, mint, berry & sunny marigold */
static const sd_pal_t PAL_JOY = {
    .bg_center      = RGB(0xFF, 0xFB, 0xF4),
    .bg_edge        = RGB(0xFC, 0xE7, 0xD2),
    .tick_maj       = RGB(0xDC, 0xC1, 0xA6),
    .tick_min       = RGB(0xEC, 0xD8, 0xC3),
    .track          = RGB(0xF0, 0xDC, 0xC6),
    .card           = RGB(0xFF, 0xFF, 0xFF),
    .card_hi        = RGB(0xFF, 0xF1, 0xE6),
    .border         = RGB(0xE8, 0xD3, 0xBD),
    .text           = RGB(0x26, 0x1B, 0x2E),
    .muted          = RGB(0x6B, 0x58, 0x74),
    .dim            = RGB(0x9A, 0x85, 0x9F),
    .primary        = RGB(0xFF, 0x5E, 0x3A),
    .primary_glow   = RGB(0xFF, 0xBD, 0xA8),
    .secondary      = RGB(0x7C, 0x3A, 0xED),
    .secondary_glow = RGB(0xC4, 0xB5, 0xFD),
    .ok             = RGB(0x0D, 0x94, 0x88),
    .ok_bg          = RGB(0xE0, 0xF7, 0xF4),
    .ok_text        = RGB(0x0F, 0x76, 0x6E),
    .warn           = RGB(0xEA, 0x8C, 0x00),
    .warn_bg        = RGB(0xFF, 0xF3, 0xD6),
    .err            = RGB(0xE1, 0x1D, 0x48),
    .err_bg         = RGB(0xFF, 0xE4, 0xEA),
    .err_text       = RGB(0xBE, 0x12, 0x3C),
    .qr_bg          = RGB(0xFF, 0xFF, 0xFF),
    .qr_fg          = RGB(0x26, 0x1B, 0x2E),
};

static sd_ui_fb_t g_bg_lut[2];
static int g_bg_ready[2] = { 0, 0 };

static inline const sd_pal_t *get_pal(sd_theme_t theme)
{
    return (theme == SD_THEME_JOY) ? &PAL_JOY : &PAL_GLACIER;
}

/* Darken color for tactile pressed-button feedback ("black-ish" press state) */
static inline uint32_t press_dim(uint32_t c)
{
    int r = (int)((c >> 16) & 0xFF) * 62 / 100;
    int g = (int)((c >> 8) & 0xFF) * 62 / 100;
    int b = (int)(c & 0xFF) * 62 / 100;
    return RGB(r, g, b);
}

static inline int ui_pressed_in(const sd_ui_state_t *ui, int x, int y, int w, int h)
{
    return ui->is_pressed &&
           ui->press_x >= x && ui->press_x < x + w &&
           ui->press_y >= y && ui->press_y < y + h;
}

static inline uint32_t blend(uint32_t dst, uint32_t src, float a)
{
    if (a <= 0.0f) return dst;
    if (a >= 1.0f) return src;
    int dr = (int)((dst >> 16) & 0xFF);
    int dg = (int)((dst >> 8) & 0xFF);
    int db = (int)(dst & 0xFF);
    int sr = (int)((src >> 16) & 0xFF);
    int sg = (int)((src >> 8) & 0xFF);
    int sb = (int)(src & 0xFF);
    int rr = dr + (int)((sr - dr) * a);
    int rg = dg + (int)((sg - dg) * a);
    int rb = db + (int)((sb - db) * a);
    if (rr < 0) rr = 0; else if (rr > 255) rr = 255;
    if (rg < 0) rg = 0; else if (rg > 255) rg = 255;
    if (rb < 0) rb = 0; else if (rb > 255) rb = 255;
    return RGB(rr, rg, rb);
}

static inline void put_px(uint32_t *px, int x, int y, uint32_t c, float a)
{
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0.0f) return;
    px[y * W + x] = blend(px[y * W + x], c, a);
}

/* ---------- Primitives ---------- */

static void draw_capsule(uint32_t *px, float x0, float y0, float x1, float y1,
                         float rad, uint32_t col)
{
    float ex = x1 - x0, ey = y1 - y0;
    float elen2 = ex * ex + ey * ey;
    int bx0 = (int)floorf(fminf(x0, x1) - rad - 2.0f);
    int bx1 = (int)ceilf(fmaxf(x0, x1) + rad + 2.0f);
    int by0 = (int)floorf(fminf(y0, y1) - rad - 2.0f);
    int by1 = (int)ceilf(fmaxf(y0, y1) + rad + 2.0f);
    if (bx0 < 0) bx0 = 0;
    if (bx1 >= W) bx1 = W - 1;
    if (by0 < 0) by0 = 0;
    if (by1 >= H) by1 = H - 1;
    for (int y = by0; y <= by1; y++) {
        for (int x = bx0; x <= bx1; x++) {
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            float t = elen2 > 1e-6f ? ((fx - x0) * ex + (fy - y0) * ey) / elen2 : 0.0f;
            if (t < 0.0f) t = 0.0f;
            if (t > 1.0f) t = 1.0f;
            float dx = fx - (x0 + t * ex), dy = fy - (y0 + t * ey);
            float d = sqrtf(dx * dx + dy * dy);
            float a = rad + 0.5f - d;
            if (a > 0.0f) put_px(px, x, y, col, a > 1.0f ? 1.0f : a);
        }
    }
}

static void fill_circle(uint32_t *px, float cx, float cy, float r, uint32_t col)
{
    int x0 = (int)floorf(cx - r - 2.0f), x1 = (int)ceilf(cx + r + 2.0f);
    int y0 = (int)floorf(cy - r - 2.0f), y1 = (int)ceilf(cy + r + 2.0f);
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= H) y1 = H - 1;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float a = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (a > 0.0f) put_px(px, x, y, col, a > 1.0f ? 1.0f : a);
        }
    }
}

static void stroke_circle(uint32_t *px, float cx, float cy, float r, float thick, uint32_t col)
{
    float ht = thick * 0.5f;
    int x0 = (int)floorf(cx - r - ht - 2.0f), x1 = (int)ceilf(cx + r + ht + 2.0f);
    int y0 = (int)floorf(cy - r - ht - 2.0f), y1 = (int)ceilf(cy + r + ht + 2.0f);
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= H) y1 = H - 1;
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
            float a = ht + 0.5f - d;
            if (a > 0.0f) put_px(px, x, y, col, a > 1.0f ? 1.0f : a);
        }
    }
}

static void fill_rrect(uint32_t *px, int x, int y, int w, int h, float r, uint32_t col)
{
    if (w <= 0 || h <= 0) return;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    int x0 = x - 1, x1 = x + w + 1, y0 = y - 1, y1 = y + h + 1;
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= H) y1 = H - 1;
    for (int py = y0; py <= y1; py++) {
        for (int pxx = x0; pxx <= x1; pxx++) {
            float fx = (float)pxx + 0.5f, fy = (float)py + 0.5f;
            float cxr = fminf(fmaxf(fx, x + r), x + w - r);
            float cyr = fminf(fmaxf(fy, y + r), y + h - r);
            float dx = fx - cxr, dy = fy - cyr;
            float a = r + 0.5f - sqrtf(dx * dx + dy * dy);
            if (a > 0.0f) put_px(px, pxx, py, col, a > 1.0f ? 1.0f : a);
        }
    }
}

static void stroke_rrect(uint32_t *px, int x, int y, int w, int h, float r, float thick, uint32_t col)
{
    if (w <= 0 || h <= 0) return;
    if (r > w * 0.5f) r = w * 0.5f;
    if (r > h * 0.5f) r = h * 0.5f;
    float ht = thick * 0.5f;
    int x0 = x - 2, x1 = x + w + 2, y0 = y - 2, y1 = y + h + 2;
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= H) y1 = H - 1;
    for (int py = y0; py <= y1; py++) {
        for (int pxx = x0; pxx <= x1; pxx++) {
            float fx = (float)pxx + 0.5f, fy = (float)py + 0.5f;
            float cxr = fminf(fmaxf(fx, x + r), x + w - r);
            float cyr = fminf(fmaxf(fy, y + r), y + h - r);
            float dx = fx - cxr, dy = fy - cyr;
            float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
            float a = ht + 0.5f - d;
            if (a > 0.0f) put_px(px, pxx, py, col, a > 1.0f ? 1.0f : a);
        }
    }
}

static void ring_arc(uint32_t *px, float r, float thick, float frac,
                     uint32_t col, uint32_t tip_col)
{
    if (frac <= 0.0f) return;
    if (frac > 1.0f) frac = 1.0f;
    float ht = thick * 0.5f;
    float sweep = 2.0f * (float)M_PI * frac;
    float sx = CX, sy = CY - r;
    float ex = CX + r * sinf(sweep), ey = CY - r * cosf(sweep);
    int x0 = (int)floorf(CX - r - ht - 3.0f), x1 = (int)ceilf(CX + r + ht + 3.0f);
    int y0 = (int)floorf(CY - r - ht - 3.0f), y1 = (int)ceilf(CY + r + ht + 3.0f);
    if (x0 < 0) x0 = 0;
    if (x1 >= W) x1 = W - 1;
    if (y0 < 0) y0 = 0;
    if (y1 >= H) y1 = H - 1;

    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float fx = (float)x + 0.5f, fy = (float)y + 0.5f;
            float dx = fx - CX, dy = fy - CY;
            float dist = sqrtf(dx * dx + dy * dy);
            float d;
            if (frac >= 0.999f) {
                d = fabsf(dist - r);
            } else {
                float ang = atan2f(dx, -dy);
                if (ang < 0.0f) ang += 2.0f * (float)M_PI;
                if (ang <= sweep) {
                    d = fabsf(dist - r);
                } else {
                    float ds = hypotf(fx - sx, fy - sy);
                    float de = hypotf(fx - ex, fy - ey);
                    d = fminf(ds, de);
                }
            }
            float a = ht + 0.5f - d;
            if (a > 0.0f) put_px(px, x, y, col, a > 1.0f ? 1.0f : a);
        }
    }
    if (tip_col && frac > 0.01f && frac < 0.999f) {
        fill_circle(px, ex, ey, ht * 0.72f, tip_col);
    }
}

/* ---------- Anti-Aliased JetBrains Mono Renderer (11px & 17px) ---------- */

static int text_w(const char *s, int scale, int track)
{
    const font_glyph_t *gl = (scale >= 2) ? FONT17_GLYPHS : FONT11_GLYPHS;
    int w = 0;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7E) c = '?';
        w += gl[c - 0x20].adv + (s[1] ? track : 0);
    }
    return w;
}

static void draw_text(uint32_t *px, int x, int y, const char *s, int scale,
                      uint32_t col, int track)
{
    const font_glyph_t *gl = (scale >= 2) ? FONT17_GLYPHS : FONT11_GLYPHS;
    const uint8_t *data = (scale >= 2) ? FONT17_DATA : FONT11_DATA;
    /* Align visual cap-height top to y so existing layout coordinates stay centered */
    int base_y = y + ((scale >= 2) ? 13 : 8);
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x20 || c > 0x7E) c = '?';
        const font_glyph_t *g = &gl[c - 0x20];
        const uint8_t *bm = data + g->off;
        int gx = x + g->left;
        int gy = base_y - g->top;
        for (int row = 0; row < g->h; row++) {
            for (int col_i = 0; col_i < g->w; col_i++) {
                uint8_t cov = bm[row * g->w + col_i];
                if (cov) put_px(px, gx + col_i, gy + row, col, (float)cov / 255.0f);
            }
        }
        x += g->adv + track;
    }
}

static void draw_text_c(uint32_t *px, int cx, int y, const char *s, int scale,
                        uint32_t col, int track)
{
    draw_text(px, cx - text_w(s, scale, track) / 2, y, s, scale, col, track);
}

/* ---------- Geometric Capsule Hero Digits ---------- */

static void draw_hero_char(uint32_t *px, float x, float y, float w, float h,
                           float r, char c, uint32_t col)
{
    float xl = x + r, xr = x + w - r;
    float yt = y + r, ym = y + h * 0.5f, yb = y + h - r;
    switch (c) {
    case '0':
        draw_capsule(px, xl, yt, xr, yt, r, col);
        draw_capsule(px, xr, yt, xr, yb, r, col);
        draw_capsule(px, xr, yb, xl, yb, r, col);
        draw_capsule(px, xl, yb, xl, yt, r, col);
        break;
    case '1':
        draw_capsule(px, xl + (xr - xl) * 0.45f, yt + (ym - yt) * 0.35f, xr, yt, r, col);
        draw_capsule(px, xr, yt, xr, yb, r, col);
        break;
    case '2':
        draw_capsule(px, xl, yt, xr, yt, r, col);
        draw_capsule(px, xr, yt, xr, ym, r, col);
        draw_capsule(px, xr, ym, xl, ym, r, col);
        draw_capsule(px, xl, ym, xl, yb, r, col);
        draw_capsule(px, xl, yb, xr, yb, r, col);
        break;
    case '3':
        draw_capsule(px, xl, yt, xr, yt, r, col);
        draw_capsule(px, xr, yt, xr, yb, r, col);
        draw_capsule(px, xl + 2.0f, ym, xr, ym, r, col);
        draw_capsule(px, xl, yb, xr, yb, r, col);
        break;
    case '4':
        draw_capsule(px, xl, yt, xl, ym, r, col);
        draw_capsule(px, xl, ym, xr, ym, r, col);
        draw_capsule(px, xr, yt, xr, yb, r, col);
        break;
    case '5':
        draw_capsule(px, xr, yt, xl, yt, r, col);
        draw_capsule(px, xl, yt, xl, ym, r, col);
        draw_capsule(px, xl, ym, xr, ym, r, col);
        draw_capsule(px, xr, ym, xr, yb, r, col);
        draw_capsule(px, xr, yb, xl, yb, r, col);
        break;
    case '6':
        draw_capsule(px, xr, yt, xl, yt, r, col);
        draw_capsule(px, xl, yt, xl, yb, r, col);
        draw_capsule(px, xl, ym, xr, ym, r, col);
        draw_capsule(px, xr, ym, xr, yb, r, col);
        draw_capsule(px, xr, yb, xl, yb, r, col);
        break;
    case '7':
        draw_capsule(px, xl, yt, xr, yt, r, col);
        draw_capsule(px, xr, yt, xl + (xr - xl) * 0.35f, yb, r, col);
        break;
    case '8':
        draw_capsule(px, xl, yt, xr, yt, r, col);
        draw_capsule(px, xr, yt, xr, yb, r, col);
        draw_capsule(px, xr, yb, xl, yb, r, col);
        draw_capsule(px, xl, yb, xl, yt, r, col);
        draw_capsule(px, xl, ym, xr, ym, r, col);
        break;
    case '9':
        draw_capsule(px, xl, yt, xr, yt, r, col);
        draw_capsule(px, xl, yt, xl, ym, r, col);
        draw_capsule(px, xl, ym, xr, ym, r, col);
        draw_capsule(px, xr, yt, xr, yb, r, col);
        draw_capsule(px, xl, yb, xr, yb, r, col);
        break;
    case '%':
        stroke_circle(px, xl + 4.0f, yt + 5.0f, 4.2f, r * 1.4f, col);
        stroke_circle(px, xr - 4.0f, yb - 5.0f, 4.2f, r * 1.4f, col);
        draw_capsule(px, xl + 1.0f, yb, xr - 1.0f, yt, r * 0.85f, col);
        break;
    default:
        break;
    }
}

static void draw_hero_centered(uint32_t *px, int cx, int y, const char *s,
                               float cw, float ch, float r, float gap, uint32_t col)
{
    int n = (int)strlen(s);
    if (n <= 0) return;
    float total = n * cw + (n - 1) * gap;
    float x = (float)cx - total * 0.5f;
    for (int i = 0; i < n; i++) {
        draw_hero_char(px, x, (float)y, cw, ch, r, s[i], col);
        x += cw + gap;
    }
}

/* ---------- Icons ---------- */

static void draw_wifi(uint32_t *px, int x, int y, uint32_t col)
{
    static const float radii[3] = {3.6f, 6.4f, 9.2f};
    for (int i = 0; i < 3; i++) {
        float r = radii[i];
        for (int py = y - 1; py <= y + 10; py++) {
            for (int pxx = x - 1; pxx <= x + 13; pxx++) {
                float dx = (float)pxx + 0.5f - (x + 6.5f);
                float dy = (float)py + 0.5f - (y + 9.5f);
                if (dy > 0.3f || fabsf(dx) > -dy * 1.15f + 0.6f) continue;
                float d = fabsf(sqrtf(dx * dx + dy * dy) - r);
                float a = 1.1f - d;
                if (a > 0.0f) put_px(px, pxx, py, col, a > 1.0f ? 1.0f : a);
            }
        }
    }
    fill_circle(px, x + 6.5f, y + 9.2f, 1.3f, col);
}

static void draw_battery(uint32_t *px, int x, int y, int pct, uint32_t col, uint32_t dim)
{
    stroke_rrect(px, x, y, 20, 9, 2.0f, 1.0f, dim);
    fill_rrect(px, x + 20, y + 2, 2, 5, 0.8f, dim);
    int fw = (pct * 16) / 100;
    if (fw < 2) fw = 2;
    if (fw > 16) fw = 16;
    fill_rrect(px, x + 2, y + 2, fw, 5, 1.0f, col);
}

static void draw_check(uint32_t *px, float cx, float cy, float s, uint32_t col)
{
    draw_capsule(px, cx - 0.42f * s, cy + 0.02f * s, cx - 0.10f * s, cy + 0.34f * s, s * 0.13f, col);
    draw_capsule(px, cx - 0.10f * s, cy + 0.34f * s, cx + 0.46f * s, cy - 0.28f * s, s * 0.13f, col);
}

static void draw_icon_drop(uint32_t *px, float cx, float cy, uint32_t col)
{
    draw_capsule(px, cx, cy - 11.0f, cx, cy + 3.0f, 1.6f, col);
    draw_capsule(px, cx - 5.5f, cy - 2.0f, cx, cy + 3.5f, 1.6f, col);
    draw_capsule(px, cx + 5.5f, cy - 2.0f, cx, cy + 3.5f, 1.6f, col);
    draw_capsule(px, cx - 10.0f, cy + 6.0f, cx - 10.0f, cy + 10.0f, 1.5f, col);
    draw_capsule(px, cx - 10.0f, cy + 10.0f, cx + 10.0f, cy + 10.0f, 1.5f, col);
    draw_capsule(px, cx + 10.0f, cy + 10.0f, cx + 10.0f, cy + 6.0f, 1.5f, col);
}

static void draw_icon_store(uint32_t *px, float cx, float cy, uint32_t col, uint32_t bg)
{
    stroke_rrect(px, (int)(cx - 10), (int)(cy - 4), 20, 15, 3.0f, 2.0f, col);
    stroke_circle(px, cx, cy - 5.0f, 5.5f, 2.0f, col);
    fill_rrect(px, (int)(cx - 9), (int)(cy - 3), 18, 13, 2.0f, bg);
    fill_circle(px, cx - 4.0f, cy + 2.0f, 1.6f, col);
    fill_circle(px, cx + 4.0f, cy + 2.0f, 1.6f, col);
}

static void draw_icon_apps(uint32_t *px, float cx, float cy, uint32_t col)
{
    fill_rrect(px, (int)(cx - 10), (int)(cy - 10), 8, 8, 2.0f, col);
    fill_rrect(px, (int)(cx + 2),  (int)(cy - 10), 8, 8, 2.0f, col);
    fill_rrect(px, (int)(cx - 10), (int)(cy + 2),  8, 8, 2.0f, col);
    stroke_rrect(px, (int)(cx + 2), (int)(cy + 2), 8, 8, 2.0f, 1.6f, col);
}

static void draw_icon_gear(uint32_t *px, float cx, float cy, uint32_t col)
{
    for (int i = 0; i < 6; i++) {
        float ang = (float)i * (float)M_PI / 3.0f;
        draw_capsule(px, cx + 7.5f * cosf(ang), cy + 7.5f * sinf(ang),
                     cx + 11.0f * cosf(ang), cy + 11.0f * sinf(ang), 1.8f, col);
    }
    stroke_circle(px, cx, cy, 7.2f, 2.4f, col);
    fill_circle(px, cx, cy, 2.4f, col);
}

/* ---------- Precomputed Background LUT per Theme ---------- */

static void init_bg_lut(sd_theme_t theme)
{
    int idx = (theme == SD_THEME_JOY) ? 1 : 0;
    const sd_pal_t *p = get_pal(theme);
    uint32_t *px = g_bg_lut[idx].pixels;
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            float dx = (float)x + 0.5f - CX;
            float dy = (float)y + 0.5f - CY;
            float d = sqrtf(dx * dx + dy * dy);
            uint32_t c;
            if (d <= 178.5f) {
                float t = d / 178.5f;
                c = blend(p->bg_edge, p->bg_center, 1.0f - t * t);
            } else if (d < 180.0f) {
                float a = (d - 178.5f) / 1.5f;
                c = blend(p->bg_edge, 0, a);
            } else {
                c = 0;
            }
            px[y * W + x] = c;
        }
    }
    for (int i = 0; i < 60; i++) {
        float ang = (float)i * 2.0f * (float)M_PI / 60.0f;
        float sa = sinf(ang), ca = cosf(ang);
        int major = (i % 5) == 0;
        float r0 = major ? 172.5f : 174.2f;
        float r1 = 176.5f;
        draw_capsule(px, CX + r0 * sa, CY - r0 * ca, CX + r1 * sa, CY - r1 * ca,
                     major ? 0.8f : 0.5f, major ? p->tick_maj : p->tick_min);
    }
    g_bg_ready[idx] = 1;
}

/* ---------- Formatting & Shared Header ---------- */

static void fmt_bytes(uint64_t b, char *out, size_t cap)
{
    if (b >= 1024ULL * 1024ULL * 1024ULL)
        snprintf(out, cap, "%.1f GB", (double)b / (1024.0 * 1024.0 * 1024.0));
    else if (b >= 1024ULL * 1024ULL)
        snprintf(out, cap, "%.1f MB", (double)b / (1024.0 * 1024.0));
    else if (b >= 1024ULL)
        snprintf(out, cap, "%.0f KB", (double)b / 1024.0);
    else
        snprintf(out, cap, "%llu B", (unsigned long long)b);
}

static void fmt_speed(uint64_t bps, char *out, size_t cap)
{
    if (bps >= 1024ULL * 1024ULL)
        snprintf(out, cap, "%.1f MB/S", (double)bps / (1024.0 * 1024.0));
    else if (bps >= 1024ULL)
        snprintf(out, cap, "%.0f KB/S", (double)bps / 1024.0);
    else
        snprintf(out, cap, "%llu B/S", (unsigned long long)bps);
}

static void draw_header(uint32_t *px, const char *title, const sd_srv_status_t *st, const sd_pal_t *p)
{
    int online = st->ip[0] && strcmp(st->ip, "0.0.0.0") != 0;
    draw_wifi(px, 108, 36, online ? p->primary : p->dim);
    draw_text(px, 126, 39, title, 1, p->muted, 1);
    int bat = st->battery_pct;
    if (bat < 0) bat = 0;
    if (bat > 100) bat = 100;
    uint32_t bc = st->is_charging ? p->primary : (bat > 20 ? p->ok : p->warn);
    draw_battery(px, 198, 38, bat, bc, p->dim);
    char bs[8];
    snprintf(bs, sizeof(bs), "%d%%", bat);
    draw_text(px, 224, 39, bs, 1, bc, 1);
}

static void draw_qr_box(uint32_t *px, int x, int y, int box_sz, float r,
                        const char *url, const sd_pal_t *p)
{
    fill_rrect(px, x, y, box_sz, box_sz, r, p->qr_bg);
    stroke_rrect(px, x, y, box_sz, box_sz, r, 1.2f, p->border);

    uint8_t grid[QR_MAX_SIZE * QR_MAX_SIZE];
    int qsz = 0;
    if (qr_encode(url, grid, &qsz) == 0 && qsz > 0) {
        int pad = (box_sz >= 200) ? 18 : 16;
        int mod = (box_sz - pad * 2) / qsz;
        if (mod < 2) mod = 2;
        int total = qsz * mod;
        int ox = x + (box_sz - total) / 2;
        int oy = y + (box_sz - total) / 2;
        for (int row = 0; row < qsz; row++) {
            for (int col = 0; col < qsz; col++) {
                if (grid[row * qsz + col]) {
                    for (int dy = 0; dy < mod; dy++)
                        for (int dx = 0; dx < mod; dx++)
                            put_px(px, ox + col * mod + dx, oy + row * mod + dy, p->qr_fg, 1.0f);
                }
            }
        }
    }
}

/* ---------- Screen 1: MAIN MENU ---------- */

static void screen_menu(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 5.5f, p->track);
    ring_arc(px, 165.0f, 5.5f, 0.20f, p->primary, p->primary_glow);
    draw_header(px, "SNOWDROP", &ui->srv, p);

    static const int tx[4] = { 62, 186, 62, 186 };
    static const int ty[4] = { 76, 76, 174, 174 };
    static const char *labels[4] = { "DROP", "STORE", "MY APPS", "SETUP" };
    static const char *subs[4]   = { "WEB & FILES", "GET APPS", "MANAGE", "THEME / OTA" };
    uint32_t acc[4] = { p->primary, p->secondary, p->ok, p->warn };

    for (int i = 0; i < 4; i++) {
        int sel = (ui->menu_sel == i);
        int x = tx[i], y = ty[i], w = 112, h = 86;
        int prs = ui_pressed_in(ui, x, y, w, h);
        uint32_t bg = prs ? press_dim(sel ? p->card_hi : p->card) : (sel ? p->card_hi : p->card);
        fill_rrect(px, x, y, w, h, 18.0f, bg);
        stroke_rrect(px, x, y, w, h, 18.0f, (sel || prs) ? 1.8f : 1.0f, (sel || prs) ? acc[i] : p->border);

        float icx = (float)x + w * 0.5f, icy = (float)y + 28.0f;
        if (i == 0) draw_icon_drop(px, icx, icy, acc[i]);
        else if (i == 1) draw_icon_store(px, icx, icy, acc[i], bg);
        else if (i == 2) draw_icon_apps(px, icx, icy, acc[i]);
        else draw_icon_gear(px, icx, icy, acc[i]);

        if (i == 2 && ui->srv.apps_count > 0) {
            fill_circle(px, x + w - 16.0f, y + 16.0f, 8.5f, p->ok_bg);
            stroke_circle(px, x + w - 16.0f, y + 16.0f, 8.5f, 1.0f, p->ok);
            char cnt[8];
            snprintf(cnt, sizeof(cnt), "%d", ui->srv.apps_count);
            draw_text_c(px, x + w - 16, y + 13, cnt, 1, p->ok_text, 0);
        }

        draw_text_c(px, x + w / 2, y + 52, labels[i], 1, p->text, 2);
        draw_text_c(px, x + w / 2, y + 68, subs[i], 1, sel ? acc[i] : p->dim, 1);
    }

    char free_s[24], foot[64];
    fmt_bytes(ui->srv.sd_free, free_s, sizeof(free_s));
    snprintf(foot, sizeof(foot), "%s FREE  -  v%s", free_s,
             ui->srv.version[0] ? ui->srv.version : SNOWDROP_VERSION);
    draw_text_c(px, 180, 276, foot, 1, p->muted, 1);
    draw_text_c(px, 180, 298, "TAP TILE  -  SWIPE EXIT", 1, p->dim, 1);
}

/* ---------- Screen 2: DROP (QR Hub) ---------- */

static void screen_drop(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.25f, p->primary, p->primary_glow);
    draw_header(px, "DROP HUB", &ui->srv, p);

    int online = ui->srv.ip[0] && strcmp(ui->srv.ip, "0.0.0.0") != 0;
    int port = ui->srv.port > 0 ? ui->srv.port : 7273;
    char url[96];
    snprintf(url, sizeof(url), "http://%s:%d",
             online ? ui->srv.ip : "0.0.0.0", port);

    if (online) {
        draw_qr_box(px, 114, 62, 132, 16.0f, url, p);

        fill_rrect(px, 52, 206, 256, 28, 14.0f, p->card);
        stroke_rrect(px, 52, 206, 256, 28, 14.0f, 1.0f, p->border);
        draw_text_c(px, 180, 217, url, 1, p->primary, 1);

        /* 5-digit session PIN badge */
        char pin_line[32];
        snprintf(pin_line, sizeof(pin_line), "PIN  %s", ui->srv.pin[0] ? ui->srv.pin : "48291");
        fill_rrect(px, 116, 244, 128, 26, 13.0f, p->card_hi);
        stroke_rrect(px, 116, 244, 128, 26, 13.0f, 1.2f, p->primary);
        draw_text_c(px, 180, 253, pin_line, 1, p->text, 2);

        draw_text_c(px, 180, 282, "TAP QR FOR FULLSCREEN", 1, p->muted, 1);
    } else {
        fill_rrect(px, 58, 86, 244, 118, 18.0f, p->card);
        stroke_rrect(px, 58, 86, 244, 118, 18.0f, 1.4f, p->warn);
        draw_wifi(px, 174, 112, p->warn);
        draw_text_c(px, 180, 142, "NO WI-FI IP YET", 1, p->text, 2);
        draw_text_c(px, 180, 166, "CONNECT WI-FI IN SETTINGS", 1, p->muted, 1);
        draw_text_c(px, 180, 184, "TAP BOX TO RETRY WLAN0", 1, p->dim, 1);

        char port_line[32];
        snprintf(port_line, sizeof(port_line), "PORT %d  -  PIN %s",
                 port, ui->srv.pin[0] ? ui->srv.pin : "48291");
        draw_text_c(px, 180, 232, port_line, 1, p->muted, 1);
        draw_text_c(px, 180, 264, "AUTO-DETECTS ONCE CONNECTED", 1, p->dim, 1);
    }
    draw_text_c(px, 180, 304, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 3: FULLSCREEN QR (Circle-Safe 240x240) ---------- */

static void screen_qr_full(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    /* Inscribed square 240x240 centered at (180,180): corner radius = 169.7px < 178.5px (zero clip!) */
    stroke_circle(px, CX, CY, 173.0f, 3.0f, p->primary);

    char url[96];
    snprintf(url, sizeof(url), "http://%s:%d",
             ui->srv.ip[0] ? ui->srv.ip : "192.168.1.42",
             ui->srv.port > 0 ? ui->srv.port : 7273);

    draw_qr_box(px, 60, 60, 240, 18.0f, url, p);

    draw_text_c(px, 180, 34, url, 1, p->muted, 1);
    draw_text_c(px, 180, 316, "TAP ANYWHERE TO CLOSE", 1, p->dim, 1);
}

/* ---------- Screen 4: STORE (Verified Catalog) ---------- */

static void screen_store(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.35f, p->secondary, p->secondary_glow);
    draw_header(px, "CATALOG", &ui->srv, p);

    static const char *names[3] = { "SSH Applet", "DiscTransfer", "+ Custom Repo" };
    static const char *metas[3] = { "linuxct - Dropbear SSH", "JackLiu56 - Wi-Fi SFTP", "Enter owner/repo on Disc" };
    static const int ys[3] = { 76, 144, 212 };
    static const int xs[3] = { 56, 44, 56 };
    static const int ws[3] = { 248, 272, 248 };

    for (int i = 0; i < 3; i++) {
        int sel = (ui->store_sel == i);
        int x = xs[i], y = ys[i], w = ws[i], h = 58;
        int prs = ui_pressed_in(ui, x, y, w, h);
        uint32_t bg = prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card);
        fill_rrect(px, x, y, w, h, 14.0f, bg);
        stroke_rrect(px, x, y, w, h, 14.0f, (sel || prs) ? 1.6f : 1.0f, (sel || prs) ? p->secondary : p->border);

        draw_text(px, x + 14, y + 14, names[i], 1, p->text, 1);

        if (i < 2) {
            int on_disc = ui->store_on_disc[i] != 0;
            int bw = on_disc ? 58 : 62, bx = x + w - bw - 12;
            fill_rrect(px, bx, y + 10, bw, 16, 8.0f, on_disc ? p->card_hi : p->ok_bg);
            stroke_rrect(px, bx, y + 10, bw, 16, 8.0f, 1.0f, on_disc ? p->primary : p->ok);
            draw_text_c(px, bx + bw / 2, y + 14, on_disc ? "ON DISC" : "VERIFIED", 1,
                        on_disc ? p->primary : p->ok_text, 0);
        } else {
            int bw = 52, bx = x + w - bw - 12;
            fill_rrect(px, bx, y + 10, bw, 16, 8.0f, p->card_hi);
            stroke_rrect(px, bx, y + 10, bw, 16, 8.0f, 1.0f, p->primary);
            draw_text_c(px, bx + bw / 2, y + 14, "SEARCH", 1, p->primary, 0);
        }

        draw_text(px, x + 14, y + 36, metas[i], 1, p->muted, 1);
    }

    draw_text_c(px, 180, 282, "TAP APP TO DOWNLOAD TO SD", 1, p->dim, 1);
    draw_text_c(px, 180, 304, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 5: APPS (Manage / Update / Remove) ---------- */

static void screen_apps(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 1.0f, p->ok, 0);
    draw_header(px, "MY APPS", &ui->srv, p);

    int has_app = ui->app_name[0] && strcmp(ui->app_name, "No apps yet") != 0;
    const char *aname = has_app ? ui->app_name : "No apps yet";
    const char *ameta = has_app ? (ui->app_meta[0] ? ui->app_meta : "Local app")
                                : "Download from Store or Drop";

    fill_circle(px, CX, 98.0f, 22.0f, p->ok_bg);
    stroke_circle(px, CX, 98.0f, 22.0f, 1.8f, has_app ? p->ok : p->dim);
    draw_icon_apps(px, CX, 98.0f, has_app ? p->ok : p->dim);

    draw_text_c(px, 180, 134, aname, 2, p->text, 1);
    draw_text_c(px, 180, 162, ameta, 1, p->muted, 1);
    if (has_app && ui->app_folder[0]) {
        char pstr[64];
        snprintf(pstr, sizeof(pstr), "apps/%s", ui->app_folder);
        draw_text_c(px, 180, 180, pstr, 1, p->dim, 0);
    }

    int can_rem = has_app && !ui->app_is_self;
    int upd_prs = has_app && ui_pressed_in(ui, 56, 202, 118, 38);
    int rem_prs = can_rem && ui_pressed_in(ui, 186, 202, 118, 38);

    fill_rrect(px, 56, 202, 118, 38, 14.0f,
               !has_app ? p->card : (upd_prs ? press_dim(p->card_hi) : p->card_hi));
    stroke_rrect(px, 56, 202, 118, 38, 14.0f, 1.5f,
                 (has_app && ui->app_can_update) ? p->primary : p->border);
    draw_text_c(px, 115, 217, "UPDATE", 1,
                (has_app && ui->app_can_update) ? p->primary : p->dim, 2);

    fill_rrect(px, 186, 202, 118, 38, 14.0f,
               !can_rem ? p->card : (rem_prs ? press_dim(p->err_bg) : p->err_bg));
    stroke_rrect(px, 186, 202, 118, 38, 14.0f, 1.5f, can_rem ? p->err : p->border);
    draw_text_c(px, 245, 217, ui->app_is_self ? "LOCKED" : "REMOVE", 1,
                can_rem ? p->err_text : p->dim, 2);

    int total = ui->app_total > 0 ? ui->app_total : (has_app ? 1 : 0);
    if (total > 6) total = 6;
    if (total > 0) {
        int start_x = 180 - ((total - 1) * 14) / 2;
        for (int i = 0; i < total; i++) {
            int active = (i == (ui->app_idx % total));
            fill_circle(px, (float)(start_x + i * 14), 264.0f, active ? 3.5f : 2.2f,
                        active ? p->ok : p->dim);
        }
    }

    draw_text_c(px, 180, 298, "SWIPE L/R  -  RIGHT BACK", 1, p->dim, 1);
}

/* ---------- Screen 6: SETTINGS & SELF-UPDATE ---------- */

static void screen_settings(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.50f, p->warn, p->primary_glow);
    draw_header(px, "SETUP", &ui->srv, p);

    /* Row 0: Theme toggle (x=46..314, y=92..156) */
    {
        int sel = (ui->settings_sel == 0);
        int prs = ui_pressed_in(ui, 46, 92, 268, 64);
        fill_rrect(px, 46, 92, 268, 64, 16.0f, prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card));
        stroke_rrect(px, 46, 92, 268, 64, 16.0f, (sel || prs) ? 1.6f : 1.0f,
                     (sel || prs) ? p->primary : p->border);
        draw_text(px, 62, 108, "UI THEME", 1, p->text, 1);
        draw_text(px, 62, 130, "TAP TO SWITCH", 1, p->muted, 1);

        const char *tname = (ui->srv.theme == SD_THEME_JOY) ? "JOY" : "GLACIER";
        int bw = 74, bx = 46 + 268 - bw - 14;
        fill_rrect(px, bx, 112, bw, 24, 12.0f, p->primary);
        draw_text_c(px, bx + bw / 2, 120, tname, 1,
                    (ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E), 1);
    }

    /* Row 1: Self-Update from GitHub (x=46..314, y=168..232) */
    {
        int sel = (ui->settings_sel == 1);
        int prs = ui_pressed_in(ui, 46, 168, 268, 64);
        fill_rrect(px, 46, 168, 268, 64, 16.0f, prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card));
        stroke_rrect(px, 46, 168, 268, 64, 16.0f, (sel || prs) ? 1.6f : 1.0f,
                     (sel || prs) ? p->ok : p->border);
        draw_text(px, 62, 184, "SELF-UPDATE", 1, p->text, 1);
        draw_text(px, 62, 206, "NightEXP34/SnowDrop", 1, p->muted, 0);

        int bw = 64, bx = 46 + 268 - bw - 14;
        fill_rrect(px, bx, 188, bw, 24, 12.0f, p->ok_bg);
        stroke_rrect(px, bx, 188, bw, 24, 12.0f, 1.0f, p->ok);
        draw_text_c(px, bx + bw / 2, 196, "CHECK", 1, p->ok_text, 1);
    }

    char free_s[24], vfoot[64];
    fmt_bytes(ui->srv.sd_free, free_s, sizeof(free_s));
    snprintf(vfoot, sizeof(vfoot), "SNOWDROP v%s  -  %s FREE", SNOWDROP_VERSION, free_s);
    draw_text_c(px, 180, 256, vfoot, 1, p->muted, 1);
    draw_text_c(px, 180, 278, "FIIO SNOWSKY DISC  -  STOCK 2.73", 1, p->dim, 0);
    draw_text_c(px, 180, 304, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 7: CIRCULAR QWERTY KEYBOARD ---------- */

typedef struct {
    int x, y, w, h;
    const char *label;
    char ch;
    int kind; /* 1=char, 2=backspace, 3=toggle sym, 4=submit */
} kbd_key_t;

static int build_kbd_layout(int sym, kbd_key_t *keys)
{
    int n = 0;
    const char *r1 = sym ? "1234567890" : "QWERTYUIOP";
    const char *r2 = sym ? "@#$_&-+()"  : "ASDFGHJKL";
    const char *r3 = sym ? "/:;?!_~"    : "ZXCVBNM";
    static char r1_lbl[10][2], r2_lbl[9][2], r3_lbl[7][2];

    /* Row 1: 10 keys (x=22..338, y=114, w=28, h=34, gap=4) */
    for (int i = 0; i < 10; i++) {
        r1_lbl[i][0] = r1[i]; r1_lbl[i][1] = '\0';
        char ch = (!sym && r1[i] >= 'A' && r1[i] <= 'Z') ? (char)(r1[i] + 32) : r1[i];
        keys[n++] = (kbd_key_t){ 22 + i * 32, 114, 28, 34, r1_lbl[i], ch, 1 };
    }
    /* Row 2: 9 keys (x=29..331, y=154, w=30, h=34, gap=4) */
    for (int i = 0; i < 9; i++) {
        r2_lbl[i][0] = r2[i]; r2_lbl[i][1] = '\0';
        char ch = (!sym && r2[i] >= 'A' && r2[i] <= 'Z') ? (char)(r2[i] + 32) : r2[i];
        keys[n++] = (kbd_key_t){ 29 + i * 34, 154, 30, 34, r2_lbl[i], ch, 1 };
    }
    /* Row 3: 123/ABC (w=36) + 7 keys (w=28, gap=4) + DEL (w=36) => x=30..330, y=194 */
    keys[n++] = (kbd_key_t){ 30, 194, 36, 34, sym ? "ABC" : "123", 0, 3 };
    for (int i = 0; i < 7; i++) {
        r3_lbl[i][0] = r3[i]; r3_lbl[i][1] = '\0';
        char ch = (!sym && r3[i] >= 'A' && r3[i] <= 'Z') ? (char)(r3[i] + 32) : r3[i];
        keys[n++] = (kbd_key_t){ 70 + i * 32, 194, 28, 34, r3_lbl[i], ch, 1 };
    }
    keys[n++] = (kbd_key_t){ 294, 194, 36, 34, "DEL", 0, 2 };

    /* Row 4 (bottom chord): /  -  SPACE  .  GO  (x=62..298, y=236, h=34) */
    keys[n++] = (kbd_key_t){ 62,  236, 32, 34, "/",     '/', 1 };
    keys[n++] = (kbd_key_t){ 98,  236, 32, 34, "-",     '-', 1 };
    keys[n++] = (kbd_key_t){ 134, 236, 70, 34, "SPACE", ' ', 1 };
    keys[n++] = (kbd_key_t){ 208, 236, 32, 34, ".",     '.', 1 };
    keys[n++] = (kbd_key_t){ 244, 236, 54, 34, "GO",    0,   4 };
    return n;
}

int sd_kbd_hit_test(int tx, int ty, int sym_mode, char *out_ch)
{
    kbd_key_t keys[36];
    int n = build_kbd_layout(sym_mode, keys);
    for (int i = 0; i < n; i++) {
        if (tx >= keys[i].x && tx < keys[i].x + keys[i].w &&
            ty >= keys[i].y && ty < keys[i].y + keys[i].h) {
            if (out_ch) *out_ch = keys[i].ch;
            return keys[i].kind;
        }
    }
    return 0;
}

static void screen_keyboard(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 169.0f, 3.5f, p->track);
    ring_arc(px, 169.0f, 3.5f, 0.25f, p->primary, p->primary_glow);

    const char *prompt = ui->kbd_prompt[0] ? ui->kbd_prompt : "GITHUB REPO";
    draw_text_c(px, 180, 44, prompt, 1, p->muted, 2);

    /* Input pill at y=64..98 (x=68..292, w=224, h=34) */
    fill_rrect(px, 68, 64, 224, 34, 14.0f, p->card);
    stroke_rrect(px, 68, 64, 224, 34, 14.0f, 1.4f, p->primary);

    char disp[40];
    const char *raw = ui->kbd_text[0] ? ui->kbd_text : "owner/repo";
    size_t rlen = strlen(raw);
    if (rlen > 28) raw += (rlen - 28);
    snprintf(disp, sizeof(disp), "%s%s", raw, ui->kbd_text[0] ? "|" : "");
    draw_text(px, 82, 77, disp, 1, ui->kbd_text[0] ? p->text : p->dim, 1);

    kbd_key_t keys[36];
    int n = build_kbd_layout(ui->kbd_sym, keys);
    for (int i = 0; i < n; i++) {
        int hi = (ui->kbd_hi == i);
        uint32_t bg = p->card;
        uint32_t bd = p->border;
        uint32_t tc = p->text;
        if (keys[i].kind == 4) {
            bg = p->primary;
            bd = p->primary;
            tc = RGB(0xFF, 0xFF, 0xFF);
        } else if (keys[i].kind == 2) {
            bg = p->err_bg;
            bd = p->err;
            tc = p->err_text;
        } else if (keys[i].kind == 3) {
            bg = p->card_hi;
            bd = p->secondary;
            tc = p->secondary;
        } else if (hi) {
            bg = p->card_hi;
            bd = p->primary;
            tc = p->primary;
        }
        fill_rrect(px, keys[i].x, keys[i].y, keys[i].w, keys[i].h, 8.0f, bg);
        stroke_rrect(px, keys[i].x, keys[i].y, keys[i].w, keys[i].h, 8.0f, hi ? 1.5f : 1.0f, bd);
        draw_text_c(px, keys[i].x + keys[i].w / 2, keys[i].y + 13, keys[i].label, 1, tc, 0);
    }

    draw_text_c(px, 180, 290, "ENTER OWNER/REPO OR SEARCH", 1, p->dim, 1);
    draw_text_c(px, 180, 310, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 7B: DIRECT INSTALL CONFIRM (YES / NO) ---------- */

static void screen_confirm(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    int yes_prs = ui_pressed_in(ui, 50, 206, 124, 44);
    int no_prs  = ui_pressed_in(ui, 186, 206, 124, 44);
    int yes_sel = (ui->confirm_sel == 0);
    int no_sel  = (ui->confirm_sel == 1);

    if (ui->confirm_mode == SD_CONFIRM_EXIT || ui->confirm_mode == SD_CONFIRM_REMOVE) {
        int is_rm = (ui->confirm_mode == SD_CONFIRM_REMOVE);
        stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
        ring_arc(px, 165.0f, 6.0f, 0.35f, p->err, 0);
        draw_header(px, is_rm ? "REMOVE" : "EXIT", &ui->srv, p);

        draw_text_c(px, 180, 114,
                    is_rm ? (ui->confirm_title[0] ? ui->confirm_title : "REMOVE APP?") : "EXIT SNOWDROP?",
                    2, p->text, 1);
        draw_text_c(px, 180, 148,
                    is_rm ? (ui->confirm_sub[0] ? ui->confirm_sub : "Delete folder from /apps") : "Return to Disc Launcher",
                    1, p->muted, 1);
        draw_text_c(px, 180, 172,
                    is_rm ? "Files on SD will be deleted" : "Web server will stop",
                    1, p->dim, 1);

        fill_rrect(px, 50, 206, 124, 44, 16.0f, yes_prs ? press_dim(p->err_bg) : p->err_bg);
        stroke_rrect(px, 50, 206, 124, 44, 16.0f, (yes_sel || yes_prs) ? 2.2f : 1.4f, p->err);
        draw_text_c(px, 112, 223, is_rm ? "REMOVE" : "YES", 1, p->err_text, 2);

        uint32_t cbg = no_prs ? press_dim(p->card_hi) : (no_sel ? p->card_hi : p->card);
        fill_rrect(px, 186, 206, 124, 44, 16.0f, cbg);
        stroke_rrect(px, 186, 206, 124, 44, 16.0f, (no_sel || no_prs) ? 2.0f : 1.2f,
                     (no_sel || no_prs) ? p->primary : p->border);
        draw_text_c(px, 248, 223, "CANCEL", 1, no_sel ? p->primary : p->muted, 2);

        draw_text_c(px, 180, 304, "SWIPE RIGHT TO CANCEL", 1, p->dim, 1);
        return;
    }

    int is_reinst = (ui->confirm_mode == SD_CONFIRM_REINSTALL);
    int is_upd    = (ui->confirm_mode == SD_CONFIRM_UPDATE);

    uint32_t accent = is_reinst ? p->warn : (ui->confirm_verified ? p->ok : p->warn);
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.50f, accent, p->primary_glow);
    draw_header(px, is_reinst ? "ON DISC" : (is_upd ? "UPDATE" : "DOWNLOAD"), &ui->srv, p);

    /* Status / verification badge pill */
    const char *badge = is_reinst ? "ALREADY ON DISC"
                      : (ui->confirm_verified ? "VERIFIED" : "UNAUDITED");
    int bw = is_reinst ? 124 : (ui->confirm_verified ? 84 : 96);
    uint32_t bbg = (is_reinst || !ui->confirm_verified) ? p->warn_bg : p->ok_bg;
    uint32_t btc = (is_reinst || !ui->confirm_verified) ? p->warn : p->ok_text;
    fill_rrect(px, 180 - bw / 2, 74, bw, 22, 11.0f, bbg);
    stroke_rrect(px, 180 - bw / 2, 74, bw, 22, 11.0f, 1.2f, accent);
    draw_text_c(px, 180, 81, badge, 1, btc, 1);

    const char *title = ui->confirm_title[0] ? ui->confirm_title : "Community App";
    const char *sub   = ui->confirm_sub[0]   ? ui->confirm_sub   : "Wi-Fi download to SD";
    draw_text_c(px, 180, 114, title, 2, p->text, 1);
    draw_text_c(px, 180, 144, sub, 1, p->muted, 1);

    const char *question = is_reinst ? "REINSTALL & OVERWRITE?"
                         : (is_upd   ? "CHECK & UPDATE APP?"
                                     : "DOWNLOAD TO /APPS?");
    draw_text_c(px, 180, 178, question, 1, p->text, 1);

    const char *act_lbl = is_reinst ? "REINSTALL" : (is_upd ? "UPDATE" : "DOWNLOAD");
    uint32_t pbg = is_reinst ? (yes_prs ? press_dim(p->warn_bg) : p->warn_bg)
                             : (yes_prs ? press_dim(p->primary) : p->primary);
    uint32_t pbd = is_reinst ? p->warn : (yes_sel ? p->primary_glow : p->primary);
    uint32_t ptc = is_reinst ? p->warn
                             : ((ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E));
    fill_rrect(px, 50, 206, 124, 44, 16.0f, pbg);
    stroke_rrect(px, 50, 206, 124, 44, 16.0f, (yes_sel || yes_prs) ? 2.2f : 1.2f, pbd);
    draw_text_c(px, 112, 223, act_lbl, 1, ptc, 1);

    fill_rrect(px, 186, 206, 124, 44, 16.0f, no_prs ? press_dim(p->card_hi) : (no_sel ? p->card_hi : p->card));
    stroke_rrect(px, 186, 206, 124, 44, 16.0f, (no_sel || no_prs) ? 2.0f : 1.2f,
                 (no_sel || no_prs) ? p->primary : p->border);
    draw_text_c(px, 248, 223, "CANCEL", 1, no_sel ? p->primary : p->muted, 2);

    draw_text_c(px, 180, 278,
                is_reinst ? "EXISTING APP BACKED UP (.PREV)" : (is_upd ? "AUTOMATIC IN-PLACE UPDATE" : "1-TIME FILE BROWSER SETUP AFTER"),
                1, p->dim, 0);
    draw_text_c(px, 180, 304, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 8: TRANSFER ---------- */

static void screen_transfer(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    float frac = ui->srv.bytes_total > 0
                     ? (float)ui->srv.bytes_done / (float)ui->srv.bytes_total
                     : (ui->transfer_stage >= 1 ? 1.0f : 0.05f);
    if (frac < 0.03f) frac = 0.03f;
    if (frac > 1.0f) frac = 1.0f;

    stroke_circle(px, CX, CY, 165.0f, 6.5f, p->track);
    uint32_t arc_col = ui->transfer_stage >= 1 ? p->secondary : p->primary;
    uint32_t tip_col = ui->transfer_stage >= 1 ? p->secondary_glow : p->primary_glow;
    ring_arc(px, 165.0f, 6.5f, frac, arc_col, tip_col);
    draw_header(px, "SNOWDROP", &ui->srv, p);

    int pct = (int)(frac * 100.0f);
    char pcts[16];
    snprintf(pcts, sizeof(pcts), "%d%%", pct);
    draw_hero_centered(px, 180, 74, pcts, 24.0f, 38.0f, 2.7f, 6.0f, p->text);

    char tel[64];
    if (ui->srv.speed_bps > 0) {
        char spd[20];
        fmt_speed(ui->srv.speed_bps, spd, sizeof(spd));
        snprintf(tel, sizeof(tel), "%s  -  %s",
                 ui->transfer_stage >= 1 ? "UNPACKING" : "RECEIVING", spd);
    } else {
        snprintf(tel, sizeof(tel), "%s",
                 ui->transfer_stage >= 1 ? "EXTRACTING ZIP" : "RECEIVING");
    }
    draw_text_c(px, 180, 126, tel, 1, arc_col, 1);

    fill_rrect(px, 48, 146, 264, 68, 14.0f, p->card);
    stroke_rrect(px, 48, 146, 264, 68, 14.0f, 1.0f, p->border);

    char nm[36];
    snprintf(nm, sizeof(nm), "%s", ui->srv.active_name[0] ? ui->srv.active_name : "applet.zip");
    if (strlen(nm) > 32) { nm[29] = '.'; nm[30] = '.'; nm[31] = '.'; nm[32] = '\0'; }
    draw_text_c(px, 180, 160, nm, 1, p->text, 1);

    fill_rrect(px, 64, 180, 232, 6, 3.0f, p->track);
    int bw = (int)(232.0f * frac);
    if (bw > 6) fill_rrect(px, 64, 180, bw, 6, 3.0f, arc_col);

    char d_s[20], t_s[20], sz_line[48];
    fmt_bytes(ui->srv.bytes_done, d_s, sizeof(d_s));
    fmt_bytes(ui->srv.bytes_total, t_s, sizeof(t_s));
    snprintf(sz_line, sizeof(sz_line), "%s / %s", d_s, t_s);
    draw_text_c(px, 180, 196, sz_line, 1, p->muted, 1);

    static const char *steps[3] = { "RX", "UNZIP", "VERIFY" };
    static const int sx[3] = { 66, 146, 226 };
    for (int i = 0; i < 3; i++) {
        int done = i < ui->transfer_stage;
        int cur = i == ui->transfer_stage;
        uint32_t bg = done ? p->ok_bg : (cur ? p->card_hi : p->card);
        uint32_t bd = done ? p->ok : (cur ? arc_col : p->border);
        uint32_t tc = done ? p->ok_text : (cur ? p->text : p->dim);
        fill_rrect(px, sx[i], 232, 68, 22, 11.0f, bg);
        stroke_rrect(px, sx[i], 232, 68, 22, 11.0f, 1.0f, bd);
        draw_text_c(px, sx[i] + 34, 239, steps[i], 1, tc, 1);
    }

    draw_text_c(px, 180, 304, "DO NOT POWER OFF", 1, p->muted, 1);
}

/* ---------- Screen 8: DONE ---------- */

static void screen_done(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.5f, p->track);
    ring_arc(px, 165.0f, 6.5f, 1.0f, p->ok, 0);
    draw_header(px, "SNOWDROP", &ui->srv, p);

    fill_circle(px, CX, 102.0f, 24.0f, p->ok_bg);
    stroke_circle(px, CX, 102.0f, 24.0f, 2.0f, p->ok);
    draw_check(px, CX, 102.0f, 26.0f, p->ok);

    const char *headline = "DOWNLOADED!";
    if (ui->done_kind == SD_DONE_UPDATED || ui->done_kind == SD_DONE_SELF_UPDATED)
        headline = "UPDATED!";
    else if (ui->done_kind == SD_DONE_UP_TO_DATE)
        headline = "UP TO DATE";
    else if (ui->done_kind == SD_DONE_REMOVED)
        headline = "REMOVED";

    draw_text_c(px, 180, 142, headline, 2, p->text, 1);

    fill_rrect(px, 48, 174, 264, 40, 14.0f, p->card);
    stroke_rrect(px, 48, 174, 264, 40, 14.0f, 1.0f, p->ok);
    draw_text_c(px, 180, 190, ui->srv.last_event[0] ? ui->srv.last_event : "Completed",
                1, p->ok_text, 1);

    if (ui->done_kind == SD_DONE_NEW_APP) {
        char path_hint[72];
        snprintf(path_hint, sizeof(path_hint), "apps/%s/app.json",
                 ui->done_folder[0] ? ui->done_folder : "<app>");
        draw_text_c(px, 180, 232, "1-TIME: OPEN FILE BROWSER", 1, p->text, 1);
        draw_text_c(px, 180, 252, path_hint, 1, p->primary, 1);
        draw_text_c(px, 180, 272, "FUTURE UPDATES ARE AUTOMATIC", 1, p->dim, 0);
    } else if (ui->done_kind == SD_DONE_UPDATED) {
        draw_text_c(px, 180, 238, "READY TO USE", 1, p->text, 1);
        draw_text_c(px, 180, 258, "NO FILE BROWSER NEEDED", 1, p->muted, 1);
    } else if (ui->done_kind == SD_DONE_SELF_UPDATED) {
        draw_text_c(px, 180, 238, "RESTART SNOWDROP TO APPLY", 1, p->text, 1);
        draw_text_c(px, 180, 258, "PREVIOUS BINARY SAVED (.PREV)", 1, p->dim, 0);
    } else if (ui->done_kind == SD_DONE_UP_TO_DATE) {
        draw_text_c(px, 180, 242, "ALREADY ON LATEST RELEASE", 1, p->muted, 1);
    } else if (ui->done_kind == SD_DONE_REMOVED) {
        draw_text_c(px, 180, 238, "DELETED FROM MICROSD", 1, p->muted, 1);
        draw_text_c(px, 180, 258, "REMOVE ICON IN DISC MENU", 1, p->dim, 0);
    }

    draw_text_c(px, 180, 296, "TAP TO CONTINUE", 1, p->dim, 1);
}

/* ---------- Screen 9: ERROR ---------- */

static void screen_error(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.5f, p->track);
    ring_arc(px, 165.0f, 6.5f, 1.0f, p->err, 0);
    draw_header(px, "SNOWDROP", &ui->srv, p);

    fill_circle(px, CX, 108.0f, 26.0f, p->err_bg);
    stroke_circle(px, CX, 108.0f, 26.0f, 2.0f, p->err);
    fill_rrect(px, 178, 94, 4, 16, 2.0f, p->err);
    fill_circle(px, CX, 118.0f, 2.4f, p->err);

    draw_text_c(px, 180, 150, ui->err_is_safety ? "SAFETY BLOCKED" : "ACTION FAILED", 2, p->err, 1);

    fill_rrect(px, 52, 182, 256, 48, 14.0f, p->err_bg);
    stroke_rrect(px, 52, 182, 256, 48, 14.0f, 1.0f, p->err);

    char msg[128];
    snprintf(msg, sizeof(msg), "%s", ui->srv.last_event[0] ? ui->srv.last_event : "Operation failed");
    if (strlen(msg) > 58) msg[58] = '\0';
    char *sp = strrchr(msg, ' ');
    if (strlen(msg) > 30 && sp && sp != msg) {
        *sp = '\0';
        draw_text_c(px, 180, 194, msg, 1, p->err_text, 1);
        draw_text_c(px, 180, 210, sp + 1, 1, p->err_text, 1);
    } else {
        draw_text_c(px, 180, 202, msg, 1, p->err_text, 1);
    }

    draw_text_c(px, 180, 248,
                ui->err_is_safety ? "TEMP FILES CLEANED" : "EXISTING APPS UNTOUCHED",
                1, p->ok, 1);
    draw_text_c(px, 180, 296, "TAP TO GO BACK", 1, p->dim, 1);
}

/* ---------- Public Entry Points ---------- */

void sd_ui_render_state(sd_ui_fb_t *fb, const sd_ui_state_t *ui, uint32_t tick_ms)
{
    (void)tick_ms;
    sd_theme_t theme = ui->srv.theme;
    int idx = (theme == SD_THEME_JOY) ? 1 : 0;
    if (!g_bg_ready[idx]) init_bg_lut(theme);
    memcpy(fb->pixels, g_bg_lut[idx].pixels, sizeof(fb->pixels));
    const sd_pal_t *p = get_pal(theme);

    switch (ui->view) {
    case SD_VIEW_MENU:     screen_menu(fb->pixels, ui, p); break;
    case SD_VIEW_DROP:     screen_drop(fb->pixels, ui, p); break;
    case SD_VIEW_QR_FULL:  screen_qr_full(fb->pixels, ui, p); break;
    case SD_VIEW_STORE:    screen_store(fb->pixels, ui, p); break;
    case SD_VIEW_APPS:     screen_apps(fb->pixels, ui, p); break;
    case SD_VIEW_SETTINGS: screen_settings(fb->pixels, ui, p); break;
    case SD_VIEW_KEYBOARD: screen_keyboard(fb->pixels, ui, p); break;
    case SD_VIEW_CONFIRM:  screen_confirm(fb->pixels, ui, p); break;
    case SD_VIEW_TRANSFER: screen_transfer(fb->pixels, ui, p); break;
    case SD_VIEW_DONE:     screen_done(fb->pixels, ui, p); break;
    case SD_VIEW_ERROR:    screen_error(fb->pixels, ui, p); break;
    }
}

void sd_ui_render(sd_ui_fb_t *fb, const sd_srv_status_t *st, uint32_t tick_ms)
{
    sd_ui_state_t ui;
    memset(&ui, 0, sizeof(ui));
    ui.srv = *st;
    switch (st->mode) {
    case SD_MODE_READY:      ui.view = SD_VIEW_DROP; break;
    case SD_MODE_UPLOADING:  ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 0; break;
    case SD_MODE_EXTRACTING: ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 1; break;
    case SD_MODE_DONE:       ui.view = SD_VIEW_DONE; break;
    case SD_MODE_ERROR:      ui.view = SD_VIEW_ERROR; break;
    }
    sd_ui_render_state(fb, &ui, tick_ms);
}

int sd_ui_save_ppm(const sd_ui_fb_t *fb, const char *path)
{
    FILE *f = fopen(path, "wb");
    if (!f) return -1;
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    unsigned char row[W * 3];
    for (int y = 0; y < H; y++) {
        for (int x = 0; x < W; x++) {
            uint32_t p = fb->pixels[y * W + x];
            row[x * 3 + 0] = (unsigned char)((p >> 16) & 0xFF);
            row[x * 3 + 1] = (unsigned char)((p >> 8) & 0xFF);
            row[x * 3 + 2] = (unsigned char)(p & 0xFF);
        }
        if (fwrite(row, 1, sizeof(row), f) != sizeof(row)) {
            fclose(f);
            return -1;
        }
    }
    fclose(f);
    return 0;
}

int sd_ui_blit_fbdev(const sd_ui_fb_t *fb, const char *fbdev_path)
{
    int fd = open(fbdev_path, O_WRONLY);
    if (fd < 0) return -1;
    ssize_t wrote = write(fd, fb->pixels, sizeof(fb->pixels));
    close(fd);
    return (wrote == (ssize_t)sizeof(fb->pixels)) ? 0 : -1;
}
