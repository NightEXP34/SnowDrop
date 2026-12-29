/* SPDX-License-Identifier: MIT */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include "ui_disc.h"
#include "ui_frost.h"
#include "wifi_mgr.h"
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

/* Theme 2: JOY (Light mode) — icy snow-blue light, zero orange */
static const sd_pal_t PAL_JOY = {
    .bg_center      = RGB(0xEC, 0xF4, 0xFB),
    .bg_edge        = RGB(0xDC, 0xEB, 0xF7),
    .tick_maj       = RGB(0xA7, 0xC6, 0xDF),
    .tick_min       = RGB(0xC9, 0xDF, 0xF2),
    .track          = RGB(0xC9, 0xDF, 0xF2),
    .card           = RGB(0xDC, 0xEB, 0xF7),
    .card_hi        = RGB(0xC9, 0xDF, 0xF2),
    .border         = RGB(0xA7, 0xC6, 0xDF),
    .text           = RGB(0x0D, 0x22, 0x33),
    .muted          = RGB(0x4E, 0x6C, 0x82),
    .dim            = RGB(0x7A, 0x96, 0xAB),
    .primary        = RGB(0x1B, 0x76, 0xB0),
    .primary_glow   = RGB(0x9C, 0xC9, 0xE8),
    .secondary      = RGB(0x15, 0x8F, 0x69),
    .secondary_glow = RGB(0x9B, 0xD9, 0xC4),
    .ok             = RGB(0x15, 0x8F, 0x69),
    .ok_bg          = RGB(0xDD, 0xF2, 0xEA),
    .ok_text        = RGB(0x0E, 0x5E, 0x45),
    .warn           = RGB(0x9E, 0x6C, 0x14),
    .warn_bg        = RGB(0xF5, 0xEA, 0xD3),
    .err            = RGB(0xC2, 0x3B, 0x56),
    .err_bg         = RGB(0xF7, 0xDE, 0xE4),
    .err_text       = RGB(0x8E, 0x24, 0x39),
    .qr_bg          = RGB(0xFF, 0xFF, 0xFF),
    .qr_fg          = RGB(0x0D, 0x22, 0x33),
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

static void draw_icon_term(uint32_t *px, float cx, float cy, uint32_t col)
{
    /* Minimalist >_ terminal emblem for SSH / CLI tools */
    draw_capsule(px, cx - 6.0f, cy - 4.5f, cx - 1.5f, cy, 1.3f, col);
    draw_capsule(px, cx - 6.0f, cy + 4.5f, cx - 1.5f, cy, 1.3f, col);
    draw_capsule(px, cx + 1.0f, cy + 4.2f, cx + 6.5f, cy + 4.2f, 1.3f, col);
}

static void draw_icon_sync(uint32_t *px, float cx, float cy, uint32_t col)
{
    /* Bi-directional transfer arrows */
    draw_capsule(px, cx - 6.5f, cy - 3.0f, cx + 6.0f, cy - 3.0f, 1.2f, col);
    draw_capsule(px, cx + 3.0f, cy - 6.0f, cx + 6.5f, cy - 3.0f, 1.2f, col);
    draw_capsule(px, cx + 3.0f, cy,        cx + 6.5f, cy - 3.0f, 1.2f, col);
    draw_capsule(px, cx - 6.0f, cy + 3.5f, cx + 6.5f, cy + 3.5f, 1.2f, col);
    draw_capsule(px, cx - 3.0f, cy + 0.5f, cx - 6.5f, cy + 3.5f, 1.2f, col);
    draw_capsule(px, cx - 3.0f, cy + 6.5f, cx - 6.5f, cy + 3.5f, 1.2f, col);
}

static void draw_icon_plus(uint32_t *px, float cx, float cy, float s, uint32_t col)
{
    draw_capsule(px, cx - s, cy, cx + s, cy, 1.6f, col);
    draw_capsule(px, cx, cy - s, cx, cy + s, 1.6f, col);
}

static void draw_icon_search(uint32_t *px, float cx, float cy, uint32_t col)
{
    stroke_circle(px, cx - 2.5f, cy - 2.5f, 7.0f, 2.0f, col);
    draw_capsule(px, cx + 2.5f, cy + 2.5f, cx + 8.5f, cy + 8.5f, 1.8f, col);
}

static void draw_icon_folder(uint32_t *px, float cx, float cy, uint32_t col, uint32_t bg)
{
    /* Classic tabbed folder silhouette */
    fill_rrect(px, (int)(cx - 10), (int)(cy - 8), 9, 4, 1.5f, col);
    stroke_rrect(px, (int)(cx - 10), (int)(cy - 5), 20, 14, 3.0f, 1.8f, col);
    fill_rrect(px, (int)(cx - 8), (int)(cy - 3), 16, 10, 1.5f, bg);
    draw_capsule(px, cx - 6.0f, cy - 5.0f, cx + 8.0f, cy - 5.0f, 0.9f, col);
}

static void draw_icon_file(uint32_t *px, float cx, float cy, uint32_t col)
{
    /* Clean document outline with corner fold & text lines */
    stroke_rrect(px, (int)(cx - 7), (int)(cy - 9), 14, 18, 2.5f, 1.6f, col);
    draw_capsule(px, cx - 3.5f, cy - 2.5f, cx + 3.5f, cy - 2.5f, 1.0f, col);
    draw_capsule(px, cx - 3.5f, cy + 2.5f, cx + 2.0f, cy + 2.5f, 1.0f, col);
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
    static const char *labels[4] = { "DROP", "STORE", "MY APPS", "FILES" };
    static const char *subs[4]   = { "WEB & PIN", "GET APPS", "MANAGE", "SD FOLDER" };
    uint32_t acc[4] = { p->primary, p->secondary, p->ok, p->warn };

    int wifi = ui->srv.ip[0] && strcmp(ui->srv.ip, "0.0.0.0") != 0;

    for (int i = 0; i < 4; i++) {
        int sel = (ui->menu_sel == i);
        int dim = (!wifi && (i == 0 || i == 1));
        int x = tx[i], y = ty[i], w = 112, h = 86;
        int prs = ui_pressed_in(ui, x, y, w, h);
        uint32_t bg = prs ? press_dim(sel ? p->card_hi : p->card) : (sel ? p->card_hi : p->card);
        fill_rrect(px, x, y, w, h, 18.0f, bg);
        stroke_rrect(px, x, y, w, h, 18.0f, (sel || prs) ? 1.8f : 1.0f,
                     dim ? p->border : ((sel || prs) ? acc[i] : p->border));

        float icx = (float)x + w * 0.5f, icy = (float)y + 28.0f;
        uint32_t ic = dim ? p->dim : acc[i];
        if (i == 0) draw_icon_drop(px, icx, icy, ic);
        else if (i == 1) draw_icon_store(px, icx, icy, ic, bg);
        else if (i == 2) draw_icon_apps(px, icx, icy, ic);
        else draw_icon_folder(px, icx, icy, ic, bg);

        if (i == 2 && ui->srv.apps_count > 0) {
            fill_circle(px, x + w - 16.0f, y + 16.0f, 8.5f, p->ok_bg);
            stroke_circle(px, x + w - 16.0f, y + 16.0f, 8.5f, 1.0f, p->ok);
            char cnt[8];
            snprintf(cnt, sizeof(cnt), "%d", ui->srv.apps_count);
            draw_text_c(px, x + w - 16, y + 13, cnt, 1, p->ok_text, 0);
        }

        draw_text_c(px, x + w / 2, y + 52, labels[i], 1, dim ? p->dim : p->text, 2);
        if (dim)
            draw_text_c(px, x + w / 2, y + 68, "NO WI-FI", 1, p->warn, 1);
        else
            draw_text_c(px, x + w / 2, y + 68, subs[i], 1, sel ? acc[i] : p->dim, 1);
    }

    char free_s[24], foot[64];
    fmt_bytes(ui->srv.sd_free, free_s, sizeof(free_s));
    snprintf(foot, sizeof(foot), "%s FREE  -  v%s", free_s,
             ui->srv.version[0] ? ui->srv.version : SNOWDROP_VERSION);
    draw_text_c(px, 180, 272, foot, 1, p->muted, 1);

    /* Bottom-center circular SETUP gear dot (r=19px, thumb-friendly & balanced) */
    int gsel = (ui->menu_sel == 4);
    int gprs = ui_pressed_in(ui, 158, 294, 44, 44);
    uint32_t gbg = gprs ? press_dim(p->card_hi) : (gsel ? p->card_hi : p->card);
    fill_circle(px, 180.0f, 315.0f, 19.0f, gbg);
    stroke_circle(px, 180.0f, 315.0f, 19.0f, (gsel || gprs) ? 1.8f : 1.2f,
                  (gsel || gprs) ? p->primary : p->border);
    draw_icon_gear(px, 180.0f, 315.0f, (gsel || gprs) ? p->primary : p->muted);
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

/* ---------- Screen 4: STORE (2x2 Scrollable Grid + Dynamic ADD APPS) ---------- */

static void screen_store(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    int app_cnt = ui->store_count;
    if (app_cnt < 0) app_cnt = 0;
    if (app_cnt > SD_STORE_MAX) app_cnt = SD_STORE_MAX;
    int total_tiles = app_cnt + 1; /* last tile is always + ADD APPS */

    int scroll = ui->store_scroll;
    if (scroll < 0) scroll = 0;
    if (scroll % 2 != 0) scroll -= 1;
    int max_scroll = total_tiles > 4 ? ((total_tiles - 1) / 2 - 1) * 2 : 0;
    if (max_scroll < 0) max_scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;

    float arc_frac = (total_tiles > 4 && max_scroll > 0)
                         ? 0.25f + 0.65f * ((float)scroll / (float)max_scroll)
                         : 0.35f;
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, arc_frac, p->secondary, p->secondary_glow);
    draw_header(px, "STORE", &ui->srv, p);

    static const int tx[4] = { 60, 186, 60, 186 };
    static const int ty[4] = { 74, 74, 172, 172 };
    const int tw = 114, th = 88;

    for (int slot = 0; slot < 4; slot++) {
        int idx = scroll + slot;
        if (idx >= total_tiles) break;

        int x = tx[slot], y = ty[slot];
        int sel = (ui->store_sel == idx);
        int prs = ui_pressed_in(ui, x, y, tw, th);

        if (idx == app_cnt) {
            /* Dynamic "+ ADD APPS" tile (always sits right after the last catalog app) */
            uint32_t bg = prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card);
            fill_rrect(px, x, y, tw, th, 18.0f, bg);
            stroke_rrect(px, x, y, tw, th, 18.0f, (sel || prs) ? 1.8f : 1.3f,
                         (sel || prs) ? p->primary : p->secondary);

            fill_circle(px, x + tw * 0.5f, y + 30.0f, 14.5f, p->card_hi);
            stroke_circle(px, x + tw * 0.5f, y + 30.0f, 14.5f, 1.4f, p->primary);
            draw_icon_plus(px, x + tw * 0.5f, y + 30.0f, 6.5f, p->primary);

            draw_text_c(px, x + tw / 2, y + 53, "ADD APPS", 1, p->text, 1);
            draw_text_c(px, x + tw / 2, y + 69, "SEARCH / REPO", 1, p->primary, 0);
            continue;
        }

        const sd_store_item_t *it = &ui->store_items[idx];
        uint32_t acc = (it->icon_kind == 0) ? p->secondary : p->primary;
        uint32_t bg = prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card);
        fill_rrect(px, x, y, tw, th, 18.0f, bg);
        stroke_rrect(px, x, y, tw, th, 18.0f, (sel || prs) ? 1.8f : 1.0f,
                     (sel || prs) ? acc : p->border);

        /* Top-left mini category badge */
        fill_rrect(px, x + 12, y + 12, 26, 26, 8.0f, p->card_hi);
        stroke_rrect(px, x + 12, y + 12, 26, 26, 8.0f, 1.0f, acc);
        if (it->icon_kind == 0)
            draw_icon_term(px, x + 25.0f, y + 25.0f, acc);
        else if (it->icon_kind == 1)
            draw_icon_sync(px, x + 25.0f, y + 25.0f, acc);
        else
            draw_icon_apps(px, x + 25.0f, y + 25.0f, acc);

        /* Top-right status pill: ON SD or compact verified checkmark */
        if (it->on_disc) {
            fill_rrect(px, x + tw - 48, y + 16, 38, 16, 8.0f, p->card_hi);
            stroke_rrect(px, x + tw - 48, y + 16, 38, 16, 8.0f, 1.0f, p->primary);
            draw_text_c(px, x + tw - 29, y + 20, "ON SD", 1, p->primary, 0);
        } else if (it->verified) {
            fill_circle(px, x + tw - 21.0f, y + 24.0f, 9.0f, p->ok_bg);
            stroke_circle(px, x + tw - 21.0f, y + 24.0f, 9.0f, 1.1f, p->ok);
            draw_check(px, x + tw - 21.0f, y + 24.0f, 9.5f, p->ok);
        }

        /* App title (clipped cleanly to fit 114px card) */
        char nm[16];
        snprintf(nm, sizeof(nm), "%s", it->name[0] ? it->name : "App");
        if (strlen(nm) > 13) { nm[11] = '.'; nm[12] = '.'; nm[13] = '\0'; }
        draw_text(px, x + 12, y + 48, nm, 1, p->text, 0);

        /* Compact version + author line */
        char sub[20];
        if (it->version[0])
            snprintf(sub, sizeof(sub), "%s", it->version);
        else
            snprintf(sub, sizeof(sub), "%s", it->author);
        draw_text(px, x + 12, y + 66, sub, 1, sel ? acc : p->muted, 1);
    }

    if (total_tiles > 4) {
        int cur_row = scroll / 2 + 1;
        int total_rows = (total_tiles + 1) / 2;
        char pg[40];
        snprintf(pg, sizeof(pg), "SWIPE U/D  -  ROW %d/%d", cur_row, total_rows);
        draw_text_c(px, 180, 276, pg, 1, p->muted, 1);
    } else {
        draw_text_c(px, 180, 276, "TAP APP OR ADD FROM GITHUB", 1, p->muted, 1);
    }
    draw_text_c(px, 180, 298, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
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

/* ---------- Screen 5B: ON-DEVICE FILE & FOLDER MANAGER ---------- */

static void screen_files(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    int moving = ui->files_moving != 0;
    int selmode = (!moving && ui->files_select_mode != 0);
    uint32_t accent = moving ? p->primary : (selmode ? p->err : p->primary);
    stroke_circle(px, CX, CY, 165.0f, 3.0f, p->track);
    if (moving || selmode)
        ring_arc(px, 165.0f, 3.0f, 0.55f, accent, 0);
    draw_header(px, moving ? "MOVE TO" : (selmode ? "SELECT" : "FILES"), &ui->srv, p);

    /* Path / Move / Select banner at y=55..73 */
    char pbuf[48];
    if (moving) {
        snprintf(pbuf, sizeof(pbuf), "MOVE: %s", ui->files_move_name);
        if (strlen(pbuf) > 26) { pbuf[24] = '.'; pbuf[25] = '.'; pbuf[26] = '\0'; }
    } else if (selmode) {
        snprintf(pbuf, sizeof(pbuf), "%d SELECTED  -  TAP ITEMS", ui->files_sel_count);
    } else if (ui->files_dir[0]) {
        snprintf(pbuf, sizeof(pbuf), "/%s", ui->files_dir);
        if (strlen(pbuf) > 26) {
            char tail[28];
            snprintf(tail, sizeof(tail), "..%s", pbuf + strlen(pbuf) - 23);
            snprintf(pbuf, sizeof(pbuf), "%s", tail);
        }
    } else {
        snprintf(pbuf, sizeof(pbuf), "/ (microSD root)");
    }
    draw_text_c(px, 180, 58, pbuf, 1,
                moving ? p->primary : (selmode ? p->err_text : p->muted), 0);

    static const int ys[3] = { 78, 138, 198 };
    static const int xs[3] = { 56, 44, 56 };
    static const int ws[3] = { 248, 272, 248 };

    if (ui->files_count <= 0) {
        fill_rrect(px, 60, 126, 240, 76, 10.0f, p->card);
        stroke_rrect(px, 60, 126, 240, 76, 10.0f, 1.0f, p->border);
        draw_icon_folder(px, 180.0f, 150.0f, p->dim, p->card);
        draw_text_c(px, 180, 174, "EMPTY FOLDER", 1, p->muted, 1);
    } else {
        int scroll = ui->files_scroll;
        if (scroll < 0) scroll = 0;
        if (ui->files_count > 3 && scroll > ui->files_count - 3)
            scroll = ui->files_count - 3;

        for (int i = 0; i < 3; i++) {
            int idx = scroll + i;
            if (idx >= ui->files_count) break;
            const sd_file_item_t *it = &ui->files_items[idx];
            int x = xs[i], y = ys[i], w = ws[i], h = 52;
            int sel = (ui->files_sel == idx);
            int chk = (selmode && it->selected && !it->locked);
            int prs = ui_pressed_in(ui, x, y, w, h);

            uint32_t bg = prs ? press_dim(p->card_hi)
                              : (chk ? p->err_bg : (sel ? p->card_hi : p->card));
            uint32_t bd = chk ? p->err : ((sel || prs) ? p->primary : p->border);
            fill_rrect(px, x, y, w, h, 10.0f, bg);
            stroke_rrect(px, x, y, w, h, 10.0f, (chk || sel || prs) ? 1.5f : 1.0f, bd);

            if (selmode) {
                /* Multi-select checkbox on left */
                int cbx = x + 12, cby = y + 17;
                if (it->locked) {
                    fill_rrect(px, cbx, cby, 18, 18, 4.0f, p->card);
                    stroke_rrect(px, cbx, cby, 18, 18, 4.0f, 1.0f, p->border);
                    draw_text_c(px, cbx + 9, cby + 5, "-", 1, p->dim, 0);
                } else {
                    fill_rrect(px, cbx, cby, 18, 18, 4.0f, chk ? p->err : p->card);
                    stroke_rrect(px, cbx, cby, 18, 18, 4.0f, 1.3f, chk ? p->err : p->muted);
                    if (chk)
                        draw_check(px, (float)(cbx + 9), (float)(cby + 9), 11.0f, RGB(0xFF, 0xFF, 0xFF));
                }
            } else if (it->is_dir) {
                draw_icon_folder(px, x + 22.0f, y + 26.0f, p->warn, bg);
            } else {
                draw_icon_file(px, x + 22.0f, y + 26.0f, p->primary);
            }

            char nm[24];
            snprintf(nm, sizeof(nm), "%s", it->name);
            int maxc = (w >= 260) ? 20 : 17;
            if ((int)strlen(nm) > maxc) { nm[maxc - 2] = '.'; nm[maxc - 1] = '.'; nm[maxc] = '\0'; }
            draw_text(px, x + 42, y + 12, nm, 1, it->locked && selmode ? p->dim : p->text, 0);

            char sub[32];
            if (it->is_dir) {
                snprintf(sub, sizeof(sub), "%s", it->locked ? "PROTECTED" : "FOLDER");
            } else {
                fmt_bytes(it->size, sub, sizeof(sub));
            }
            draw_text(px, x + 42, y + 32, sub, 1, it->locked ? p->dim : p->muted, 0);

            if (!selmode && !moving) {
                if (it->is_dir) {
                    int bx = x + w - 42;
                    int bprs = ui_pressed_in(ui, bx, y + 12, 32, 28);
                    fill_rrect(px, bx, y + 14, 32, 24, 7.0f, bprs ? press_dim(p->card_hi) : p->card_hi);
                    stroke_rrect(px, bx, y + 14, 32, 24, 7.0f, 1.0f, p->border);
                    draw_text_c(px, bx + 16, y + 22, "...", 1, p->muted, 0);
                } else {
                    draw_text_c(px, x + w - 18, y + 22, ">", 1, p->dim, 0);
                }
            }
        }
    }

    /* Bottom action buttons at y=262..292 */
    if (moving) {
        int mprs = ui_pressed_in(ui, 72, 262, 124, 30);
        int cprs = ui_pressed_in(ui, 204, 262, 84, 30);
        fill_rrect(px, 72, 262, 124, 30, 8.0f, mprs ? press_dim(p->primary) : p->primary);
        draw_text_c(px, 134, 273, "MOVE HERE", 1,
                    (ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E), 1);

        fill_rrect(px, 204, 262, 84, 30, 8.0f, cprs ? press_dim(p->card_hi) : p->card);
        stroke_rrect(px, 204, 262, 84, 30, 8.0f, 1.2f, p->border);
        draw_text_c(px, 246, 273, "CANCEL", 1, p->muted, 1);
    } else if (selmode) {
        int lprs = ui_pressed_in(ui, 66, 262, 130, 30);
        int rprs = ui_pressed_in(ui, 204, 262, 90, 30);
        if (ui->files_sel_count > 0) {
            char dlbl[24];
            snprintf(dlbl, sizeof(dlbl), "DELETE (%d)", ui->files_sel_count);
            fill_rrect(px, 66, 262, 130, 30, 8.0f, lprs ? press_dim(p->err_bg) : p->err_bg);
            stroke_rrect(px, 66, 262, 130, 30, 8.0f, 1.3f, p->err);
            draw_text_c(px, 131, 273, dlbl, 1, p->err_text, 1);
        } else {
            fill_rrect(px, 66, 262, 130, 30, 8.0f, lprs ? press_dim(p->card_hi) : p->card_hi);
            stroke_rrect(px, 66, 262, 130, 30, 8.0f, 1.2f, p->primary);
            draw_text_c(px, 131, 273, "SELECT ALL", 1, p->primary, 1);
        }

        fill_rrect(px, 204, 262, 90, 30, 8.0f, rprs ? press_dim(p->card_hi) : p->card);
        stroke_rrect(px, 204, 262, 90, 30, 8.0f, 1.2f, p->border);
        draw_text_c(px, 249, 273, "CANCEL", 1, p->muted, 1);
    } else {
        int sprs = ui_pressed_in(ui, 66, 262, 108, 30);
        int nprs = ui_pressed_in(ui, 182, 262, 112, 30);
        fill_rrect(px, 66, 262, 108, 30, 8.0f, sprs ? press_dim(p->card_hi) : p->card);
        stroke_rrect(px, 66, 262, 108, 30, 8.0f, 1.2f, p->border);
        draw_text_c(px, 120, 273, "SELECT", 1, p->text, 1);

        fill_rrect(px, 182, 262, 112, 30, 8.0f, nprs ? press_dim(p->card_hi) : p->card_hi);
        stroke_rrect(px, 182, 262, 112, 30, 8.0f, 1.2f, p->primary);
        draw_text_c(px, 238, 273, "+ FOLDER", 1, p->primary, 1);
    }

    if (ui->files_toast[0]) {
        draw_text_c(px, 180, 304, ui->files_toast, 1, p->ok, 0);
    } else {
        draw_text_c(px, 180, 304, selmode ? "SWIPE U/D SCROLL - R CANCEL" : "SWIPE U/D SCROLL - R UP", 1, p->dim, 0);
    }
}

/* ---------- Screen 5C: ON-DEVICE FILE/FOLDER ACTION SHEET ---------- */

static void screen_file_act(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.50f, p->primary, p->primary_glow);
    draw_header(px, ui->files_act_is_dir ? "FOLDER" : "FILE", &ui->srv, p);

    fill_circle(px, CX, 94.0f, 21.0f, p->card_hi);
    stroke_circle(px, CX, 94.0f, 21.0f, 1.6f, ui->files_act_is_dir ? p->warn : p->primary);
    if (ui->files_act_is_dir)
        draw_icon_folder(px, CX, 94.0f, p->warn, p->card_hi);
    else
        draw_icon_file(px, CX, 94.0f, p->primary);

    char nm[26];
    snprintf(nm, sizeof(nm), "%s", ui->files_act_name[0] ? ui->files_act_name : "Item");
    if (strlen(nm) > 22) { nm[20] = '.'; nm[21] = '.'; nm[22] = '\0'; }
    draw_text_c(px, 180, 128, nm, 2, p->text, 1);

    char sub[48];
    if (ui->files_act_locked) {
        snprintf(sub, sizeof(sub), "Protected SnowDrop folder");
    } else if (ui->files_act_is_dir) {
        snprintf(sub, sizeof(sub), "/%s", ui->files_dir[0] ? ui->files_dir : "");
    } else {
        fmt_bytes(ui->files_act_size, sub, sizeof(sub));
    }
    draw_text_c(px, 180, 156, sub, 1, p->muted, 0);

    int locked = ui->files_act_locked != 0;
    int rprs = !locked && ui_pressed_in(ui, 52, 184, 122, 40);
    int mprs = !locked && ui_pressed_in(ui, 186, 184, 122, 40);
    int dprs = !locked && ui_pressed_in(ui, 96, 236, 168, 38);

    fill_rrect(px, 52, 184, 122, 40, 14.0f, locked ? p->card : (rprs ? press_dim(p->card_hi) : p->card_hi));
    stroke_rrect(px, 52, 184, 122, 40, 14.0f, 1.4f, locked ? p->border : p->primary);
    draw_text_c(px, 113, 200, "RENAME", 1, locked ? p->dim : p->primary, 2);

    fill_rrect(px, 186, 184, 122, 40, 14.0f, locked ? p->card : (mprs ? press_dim(p->card_hi) : p->card_hi));
    stroke_rrect(px, 186, 184, 122, 40, 14.0f, 1.4f, locked ? p->border : p->secondary);
    draw_text_c(px, 247, 200, "MOVE", 1, locked ? p->dim : p->secondary, 2);

    fill_rrect(px, 96, 236, 168, 38, 14.0f, locked ? p->card : (dprs ? press_dim(p->err_bg) : p->err_bg));
    stroke_rrect(px, 96, 236, 168, 38, 14.0f, 1.4f, locked ? p->border : p->err);
    draw_text_c(px, 180, 251, locked ? "LOCKED" : "DELETE", 1, locked ? p->dim : p->err_text, 2);

    draw_text_c(px, 180, 302, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 6: SETTINGS & SELF-UPDATE ---------- */

static void screen_settings(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.50f, p->warn, p->primary_glow);
    draw_header(px, "SETUP", &ui->srv, p);

    /* Row 0: UI Style (x=46..314, y=76..126) */
    {
        int sel = (ui->settings_sel == 0);
        int prs = ui_pressed_in(ui, 46, 76, 268, 50);
        fill_rrect(px, 46, 76, 268, 50, 16.0f, prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card));
        stroke_rrect(px, 46, 76, 268, 50, 16.0f, (sel || prs) ? 1.6f : 1.0f,
                     (sel || prs) ? p->primary : p->border);
        draw_text(px, 62, 92, "UI STYLE", 1, p->text, 1);

        const char *sname = (ui->srv.ui_style == SD_UI_FROST) ? "FROST" : "GLACIER";
        int bw = 74, bx = 46 + 268 - bw - 14;
        fill_rrect(px, bx, 89, bw, 24, 12.0f, p->primary);
        draw_text_c(px, bx + bw / 2, 97, sname, 1,
                    (ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E), 1);
    }

    /* Row 1: Appearance (x=46..314, y=136..186) */
    {
        int sel = (ui->settings_sel == 1);
        int prs = ui_pressed_in(ui, 46, 136, 268, 50);
        fill_rrect(px, 46, 136, 268, 50, 16.0f, prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card));
        stroke_rrect(px, 46, 136, 268, 50, 16.0f, (sel || prs) ? 1.6f : 1.0f,
                     (sel || prs) ? p->primary : p->border);
        draw_text(px, 62, 152, "APPEARANCE", 1, p->text, 1);

        const char *tname = (ui->srv.theme == SD_THEME_JOY) ? "LIGHT" : "DARK";
        int bw = 64, bx = 46 + 268 - bw - 14;
        fill_rrect(px, bx, 149, bw, 24, 12.0f, p->primary);
        draw_text_c(px, bx + bw / 2, 157, tname, 1,
                    (ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E), 1);
    }

    /* Row 2: Self-Update from GitHub (x=46..314, y=196..246) */
    {
        int sel = (ui->settings_sel == 2);
        int prs = ui_pressed_in(ui, 46, 196, 268, 50);
        fill_rrect(px, 46, 196, 268, 50, 16.0f, prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card));
        stroke_rrect(px, 46, 196, 268, 50, 16.0f, (sel || prs) ? 1.6f : 1.0f,
                     (sel || prs) ? p->ok : p->border);
        draw_text(px, 62, 212, "SELF-UPDATE", 1, p->text, 1);

        int bw = 64, bx = 46 + 268 - bw - 14;
        fill_rrect(px, bx, 209, bw, 24, 12.0f, p->ok_bg);
        stroke_rrect(px, bx, 209, bw, 24, 12.0f, 1.0f, p->ok);
        draw_text_c(px, bx + bw / 2, 217, "CHECK", 1, p->ok_text, 1);
    }

    char free_s[24], vfoot[64];
    fmt_bytes(ui->srv.sd_free, free_s, sizeof(free_s));
    snprintf(vfoot, sizeof(vfoot), "SNOWDROP v%s  -  %s FREE", SNOWDROP_VERSION, free_s);
    draw_text_c(px, 180, 256, vfoot, 1, p->muted, 1);
    draw_text_c(px, 180, 278,
                os_is_diskos() ? "FIIO SNOWSKY DISC  -  DISKOS" : "FIIO SNOWSKY DISC  -  STOCK 2.73",
                1, p->dim, 0);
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

    const char *prompt = ui->kbd_prompt[0] ? ui->kbd_prompt : "ADD APPS";
    draw_text_c(px, 180, 44, prompt, 1, p->muted, 2);

    /* Input pill at y=64..98 (x=68..292, w=224, h=34) */
    fill_rrect(px, 68, 64, 224, 34, 14.0f, p->card);
    stroke_rrect(px, 68, 64, 224, 34, 14.0f, 1.4f, ui->kbd_hint[0] ? p->warn : p->primary);

    char disp[40];
    const char *raw = ui->kbd_text[0] ? ui->kbd_text : "owner/repo or search";
    size_t rlen = strlen(raw);
    if (rlen > 26) raw += (rlen - 26);
    snprintf(disp, sizeof(disp), "%s%s", raw, ui->kbd_text[0] ? "|" : "");
    draw_text(px, 82, 77, disp, 1, ui->kbd_text[0] ? p->text : p->dim, 0);

    kbd_key_t keys[36];
    int n = build_kbd_layout(ui->kbd_sym, keys);
    for (int i = 0; i < n; i++) {
        int hi = (ui->kbd_hi == i);
        int prs = ui_pressed_in(ui, keys[i].x, keys[i].y, keys[i].w, keys[i].h);
        uint32_t bg = p->card;
        uint32_t bd = p->border;
        uint32_t tc = p->text;
        if (keys[i].kind == 4) {
            bg = prs ? press_dim(p->primary) : p->primary;
            bd = p->primary;
            tc = (ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E);
        } else if (keys[i].kind == 2) {
            bg = prs ? press_dim(p->err_bg) : p->err_bg;
            bd = p->err;
            tc = p->err_text;
        } else if (keys[i].kind == 3) {
            bg = prs ? press_dim(p->card_hi) : p->card_hi;
            bd = p->secondary;
            tc = p->secondary;
        } else if (hi || prs) {
            bg = prs ? press_dim(p->card_hi) : p->card_hi;
            bd = p->primary;
            tc = p->primary;
        }
        fill_rrect(px, keys[i].x, keys[i].y, keys[i].w, keys[i].h, 8.0f, bg);
        stroke_rrect(px, keys[i].x, keys[i].y, keys[i].w, keys[i].h, 8.0f, (hi || prs) ? 1.5f : 1.0f, bd);
        draw_text_c(px, keys[i].x + keys[i].w / 2, keys[i].y + 13, keys[i].label, 1, tc, 0);
    }

    if (ui->kbd_hint[0]) {
        draw_text_c(px, 180, 288, ui->kbd_hint, 1, p->warn, 1);
    } else {
        draw_text_c(px, 180, 288, "FILTERS 'SNOWSKY DISC' REPOS", 1, p->dim, 0);
    }
    draw_text_c(px, 180, 308, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
}

/* ---------- Screen 7A: GITHUB SEARCH RESULTS ---------- */

static void screen_search(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, ui->search_busy ? 0.65f : 0.45f, p->primary, p->primary_glow);
    draw_header(px, "SEARCH", &ui->srv, p);

    if (ui->search_busy) {
        fill_circle(px, CX, 122.0f, 24.0f, p->card_hi);
        stroke_circle(px, CX, 122.0f, 24.0f, 1.8f, p->primary);
        draw_icon_search(px, CX, 122.0f, p->primary);
        draw_text_c(px, 180, 164, "SEARCHING...", 2, p->text, 1);

        char qpill[48];
        snprintf(qpill, sizeof(qpill), "%s", ui->search_query[0] ? ui->search_query : "snowsky disc");
        if (strlen(qpill) > 26) { qpill[24] = '.'; qpill[25] = '.'; qpill[26] = '\0'; }
        fill_rrect(px, 68, 198, 224, 28, 14.0f, p->card);
        stroke_rrect(px, 68, 198, 224, 28, 14.0f, 1.0f, p->border);
        draw_text_c(px, 180, 208, qpill, 1, p->primary, 0);

        draw_text_c(px, 180, 250, "FILTER: SNOWSKY DISC REPOS", 1, p->dim, 0);
        return;
    }

    if (ui->search_count <= 0) {
        fill_circle(px, CX, 114.0f, 22.0f, p->warn_bg);
        stroke_circle(px, CX, 114.0f, 22.0f, 1.6f, p->warn);
        draw_icon_search(px, CX, 114.0f, p->warn);

        draw_text_c(px, 180, 150, "NO DISC APPS FOUND", 2, p->text, 1);
        fill_rrect(px, 50, 184, 260, 44, 14.0f, p->card);
        stroke_rrect(px, 50, 184, 260, 44, 14.0f, 1.0f, p->border);
        const char *msg = ui->search_err[0] ? ui->search_err : "No 'snowsky disc' repo matched";
        draw_text_c(px, 180, 202, msg, 1, p->muted, 0);

        draw_text_c(px, 180, 252, "TAP TO EDIT SEARCH", 1, p->primary, 1);
        draw_text_c(px, 180, 298, "SWIPE RIGHT TO BACK", 1, p->dim, 1);
        return;
    }

    static const int ys[3] = { 76, 138, 200 };
    static const int xs[3] = { 56, 44, 56 };
    static const int ws[3] = { 248, 272, 248 };

    int scroll = ui->search_scroll;
    if (scroll < 0) scroll = 0;
    if (ui->search_count > 3 && scroll > ui->search_count - 3)
        scroll = ui->search_count - 3;

    for (int i = 0; i < 3; i++) {
        int idx = scroll + i;
        if (idx >= ui->search_count) break;
        const sd_search_item_t *it = &ui->search_items[idx];
        int x = xs[i], y = ys[i], w = ws[i], h = 54;
        int sel = (ui->search_sel == idx);
        int prs = ui_pressed_in(ui, x, y, w, h);

        uint32_t bg = prs ? press_dim(p->card_hi) : (sel ? p->card_hi : p->card);
        fill_rrect(px, x, y, w, h, 14.0f, bg);
        stroke_rrect(px, x, y, w, h, 14.0f, (sel || prs) ? 1.6f : 1.0f,
                     (sel || prs) ? p->primary : p->border);

        char rname[26], owner[28];
        snprintf(rname, sizeof(rname), "%s", it->name);
        if (strlen(rname) > 21) { rname[19] = '.'; rname[20] = '.'; rname[21] = '\0'; }
        snprintf(owner, sizeof(owner), "%s", it->owner);
        if (strlen(owner) > 22) { owner[20] = '.'; owner[21] = '.'; owner[22] = '\0'; }

        draw_text(px, x + 14, y + 12, rname, 1, p->text, 0);
        draw_text(px, x + 14, y + 32, owner, 1, p->muted, 0);

        char st_lbl[12];
        snprintf(st_lbl, sizeof(st_lbl), "*%d", it->stars);
        int bw = 42, bx = x + w - bw - 12;
        fill_rrect(px, bx, y + 17, bw, 20, 10.0f, p->warn_bg);
        stroke_rrect(px, bx, y + 17, bw, 20, 10.0f, 1.0f, p->warn);
        draw_text_c(px, bx + bw / 2, y + 23, st_lbl, 1, p->warn, 0);
    }

    char foot[44];
    snprintf(foot, sizeof(foot), "%d FOUND  -  TAP TO CHECK", ui->search_count);
    draw_text_c(px, 180, 272, foot, 1, p->muted, 1);
    draw_text_c(px, 180, 296, "SWIPE U/D SCROLL - R BACK", 1, p->dim, 0);
}

/* ---------- Screen 7B: DIRECT INSTALL CONFIRM (YES / NO) ---------- */

static void screen_confirm(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    int yes_prs = ui_pressed_in(ui, 50, 206, 124, 44);
    int no_prs  = ui_pressed_in(ui, 186, 206, 124, 44);
    int yes_sel = (ui->confirm_sel == 0);
    int no_sel  = (ui->confirm_sel == 1);

    if (ui->confirm_mode == SD_CONFIRM_EXIT || ui->confirm_mode == SD_CONFIRM_REMOVE ||
        ui->confirm_mode == SD_CONFIRM_DELETE_FILE) {
        int is_rm = (ui->confirm_mode == SD_CONFIRM_REMOVE ||
                     ui->confirm_mode == SD_CONFIRM_DELETE_FILE);
        int is_del_f = (ui->confirm_mode == SD_CONFIRM_DELETE_FILE);
        stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
        ring_arc(px, 165.0f, 6.0f, 0.35f, p->err, 0);
        draw_header(px, is_del_f ? "DELETE" : (is_rm ? "REMOVE" : "EXIT"), &ui->srv, p);

        draw_text_c(px, 180, 114,
                    is_rm ? (ui->confirm_title[0] ? ui->confirm_title : "DELETE?") : "EXIT SNOWDROP?",
                    2, p->text, 1);
        draw_text_c(px, 180, 148,
                    is_rm ? (ui->confirm_sub[0] ? ui->confirm_sub : "Delete from microSD") : "Return to Disc Launcher",
                    1, p->muted, 1);
        draw_text_c(px, 180, 172,
                    is_rm ? "Cannot be undone" : "Web server will stop",
                    1, p->dim, 1);

        fill_rrect(px, 50, 206, 124, 44, 16.0f, yes_prs ? press_dim(p->err_bg) : p->err_bg);
        stroke_rrect(px, 50, 206, 124, 44, 16.0f, (yes_sel || yes_prs) ? 2.2f : 1.4f, p->err);
        draw_text_c(px, 112, 223, is_del_f ? "DELETE" : (is_rm ? "REMOVE" : "YES"), 1, p->err_text, 2);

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

    int is_dl = (ui->srv.mode == SD_MODE_DOWNLOADING);
    char tel[64];
    const char *verb = is_dl ? "SENDING"
                             : (ui->transfer_stage >= 1 ? "UNPACKING" : "RECEIVING");
    if (ui->srv.speed_bps > 0) {
        char spd[20];
        fmt_speed(ui->srv.speed_bps, spd, sizeof(spd));
        snprintf(tel, sizeof(tel), "%s  -  %s", verb, spd);
    } else {
        snprintf(tel, sizeof(tel), "%s",
                 is_dl ? "SENDING TO DEVICE"
                       : (ui->transfer_stage >= 1 ? "EXTRACTING ZIP" : "RECEIVING"));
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

    static const char *rx_steps[3] = { "RX", "UNZIP", "VERIFY" };
    static const char *tx_steps[3] = { "READ", "SEND", "DONE" };
    const char **steps = is_dl ? tx_steps : rx_steps;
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
        if (os_is_diskos()) {
            draw_text_c(px, 180, 238, "ADDED TO DISKOS APPS MENU", 1, p->text, 1);
            draw_text_c(px, 180, 258, "LAUNCH FROM DISKOS APPS", 1, p->primary, 1);
        } else {
            char path_hint[72];
            snprintf(path_hint, sizeof(path_hint), "apps/%s/app.json",
                     ui->done_folder[0] ? ui->done_folder : "<app>");
            draw_text_c(px, 180, 232, "1-TIME: OPEN FILE BROWSER", 1, p->text, 1);
            draw_text_c(px, 180, 252, path_hint, 1, p->primary, 1);
            draw_text_c(px, 180, 272, "FUTURE UPDATES ARE AUTOMATIC", 1, p->dim, 0);
        }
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

/* ---------- Screen 10: OFFLINE (no Wi-Fi) ---------- */

static void screen_offline(uint32_t *px, const sd_ui_state_t *ui, const sd_pal_t *p)
{
    stroke_circle(px, CX, CY, 165.0f, 6.0f, p->track);
    ring_arc(px, 165.0f, 6.0f, 0.15f, p->warn, 0);
    draw_header(px, "OFFLINE", &ui->srv, p);

    fill_circle(px, CX, 104.0f, 26.0f, p->warn_bg);
    stroke_circle(px, CX, 104.0f, 26.0f, 1.8f, p->warn);
    draw_wifi(px, 174, 92, p->warn);

    draw_text_c(px, 180, 146, "NO WI-FI", 2, p->text, 1);
    draw_text_c(px, 180, 176, "CONNECT WI-FI IN SETTINGS", 1, p->muted, 1);
    draw_text_c(px, 180, 196, "NEEDED FOR DROP AND STORE", 1, p->dim, 1);

    int rprs = ui_pressed_in(ui, 50, 214, 124, 44);
    int bprs = ui_pressed_in(ui, 186, 214, 124, 44);
    fill_rrect(px, 50, 214, 124, 44, 16.0f, rprs ? press_dim(p->primary) : p->primary);
    draw_text_c(px, 112, 231, "RETRY", 1,
                (ui->srv.theme == SD_THEME_JOY) ? RGB(0xFF, 0xFF, 0xFF) : RGB(0x0A, 0x0B, 0x0E), 2);
    fill_rrect(px, 186, 214, 124, 44, 16.0f, bprs ? press_dim(p->card_hi) : p->card_hi);
    stroke_rrect(px, 186, 214, 124, 44, 16.0f, 1.2f, p->border);
    draw_text_c(px, 248, 231, "BACK", 1, p->muted, 2);

    draw_text_c(px, 180, 300, "AUTO-RECONNECTS ONCE LINKED", 1, p->dim, 1);
}

/* ---------- Public Entry Points ---------- */

void sd_ui_render_state(sd_ui_fb_t *fb, const sd_ui_state_t *ui, uint32_t tick_ms)
{
    (void)tick_ms;
    if (ui->srv.ui_style == SD_UI_FROST && ui_frost_render(fb, ui)) return;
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
    case SD_VIEW_FILES:    screen_files(fb->pixels, ui, p); break;
    case SD_VIEW_FILE_ACT: screen_file_act(fb->pixels, ui, p); break;
    case SD_VIEW_SETTINGS: screen_settings(fb->pixels, ui, p); break;
    case SD_VIEW_KEYBOARD: screen_keyboard(fb->pixels, ui, p); break;
    case SD_VIEW_SEARCH:   screen_search(fb->pixels, ui, p); break;
    case SD_VIEW_CONFIRM:  screen_confirm(fb->pixels, ui, p); break;
    case SD_VIEW_TRANSFER: screen_transfer(fb->pixels, ui, p); break;
    case SD_VIEW_DONE:     screen_done(fb->pixels, ui, p); break;
    case SD_VIEW_ERROR:    screen_error(fb->pixels, ui, p); break;
    case SD_VIEW_OFFLINE:  screen_offline(fb->pixels, ui, p); break;
    }
}

void sd_ui_render(sd_ui_fb_t *fb, const sd_srv_status_t *st, uint32_t tick_ms)
{
    sd_ui_state_t ui;
    memset(&ui, 0, sizeof(ui));
    ui.srv = *st;
    switch (st->mode) {
    case SD_MODE_READY:       ui.view = SD_VIEW_DROP; break;
    case SD_MODE_UPLOADING:   ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 0; break;
    case SD_MODE_DOWNLOADING: ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 1; break;
    case SD_MODE_EXTRACTING:  ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 1; break;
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
