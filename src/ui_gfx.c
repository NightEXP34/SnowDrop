/* SPDX-License-Identifier: MIT */
/* Snowdrop graphics: frost palettes, cached LUT background, AA primitives, rounded font. */
#include <math.h>
#include <string.h>
#include "ui_gfx.h"
#include "font_rounded.h"

const ui_frost_pal_t UI_FROST_DARK = {
    0,
    GFX_RGB(0x0a,0x14,0x1d), GFX_RGB(0x0c,0x23,0x34), GFX_RGB(0x15,0x35,0x4d),
    GFX_RGB(0x07,0x14,0x1f), GFX_RGB(0x11,0x22,0x30), GFX_RGB(0x1b,0x32,0x44),
    GFX_RGB(0xea,0xf6,0xfb), GFX_RGB(0x0a,0x14,0x1d), GFX_RGB(0x9a,0xd5,0xe8),
    GFX_RGB(0x86,0xa3,0xb4), GFX_RGB(0x78,0xec,0xc4), GFX_RGB(0x16,0x35,0x2f),
    GFX_RGB(0xef,0xca,0x85), GFX_RGB(0x3a,0x2e,0x18), GFX_RGB(0xe5,0x8a,0x9a),
    GFX_RGB(0x6e,0x2f,0x3d),
    GFX_RGB(0x9a,0xd5,0xe8), GFX_RGB(0x7f,0xe0,0xff), GFX_RGB(0xb4,0xa8,0xff),
    GFX_RGB(0x78,0xec,0xc4), GFX_RGB(0xff,0xd9,0xa0), GFX_RGB(0x78,0xec,0xc4),
    GFX_RGB(0xe5,0x8a,0x9a),
    GFX_RGB(0x0b,0x20,0x30), GFX_RGB(0x4b,0xb8,0xd8), GFX_RGB(0xd8,0xf6,0xff),
    GFX_RGB(0xff,0xff,0xff)
};

const ui_frost_pal_t UI_FROST_LIGHT = {
    1,
    GFX_RGB(0xeb,0xf4,0xfb), GFX_RGB(0xd8,0xe9,0xf6), GFX_RGB(0xc5,0xdf,0xf2),
    GFX_RGB(0xf6,0xfb,0xff), GFX_RGB(0xdd,0xeb,0xf7), GFX_RGB(0xc8,0xdf,0xf2),
    GFX_RGB(0x0c,0x22,0x33), GFX_RGB(0xff,0xff,0xff), GFX_RGB(0x1d,0x76,0xad),
    GFX_RGB(0x4f,0x6d,0x82), GFX_RGB(0x14,0x88,0x62), GFX_RGB(0xd1,0xf0,0xe5),
    GFX_RGB(0x9e,0x6c,0x14), GFX_RGB(0xf6,0xe8,0xc8), GFX_RGB(0xc2,0x3b,0x56),
    GFX_RGB(0xf7,0xd8,0xdf),
    GFX_RGB(0x3b,0x9a,0xd6), GFX_RGB(0x1b,0x8e,0xc7), GFX_RGB(0x6b,0x5e,0xd6),
    GFX_RGB(0x15,0x8f,0x69), GFX_RGB(0x3a,0x83,0xb8), GFX_RGB(0x15,0x8f,0x69),
    GFX_RGB(0xc7,0x44,0x5e),
    GFX_RGB(0xcf,0xe5,0xf5), GFX_RGB(0x2e,0xa3,0xd4), GFX_RGB(0x16,0x69,0x99),
    GFX_RGB(0xff,0xff,0xff)
};

/* ---- cached LUT background ---- */
static uint8_t g_circle_mask[UI_W * UI_H];
static float g_rad_lut[UI_W * UI_H];
static float g_ring_lut[UI_W * UI_H];
static uint32_t g_bg_cache[UI_W * UI_H];
static uint32_t g_bg_key_base, g_bg_key_tint;
static int g_bg_key_light = -1;
static int g_lut_ready;

static float clamp01(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

static void lut_build(void)
{
    for (int y = 0; y < UI_H; y++) for (int x = 0; x < UI_W; x++) {
        int i = y * UI_W + x;
        float dx = x + 0.5f - UI_CX, dy = y + 0.5f - UI_CY;
        float d = sqrtf(dx * dx + dy * dy);
        g_circle_mask[i] = (uint8_t)(clamp01(UI_R - d + 0.5f) * 255.f);
        float dr = sqrtf((x + 0.5f - 180.f) * (x + 0.5f - 180.f) +
                         (y + 0.5f) * (y + 0.5f));
        g_rad_lut[i] = clamp01(1.f - dr / 306.f);
        float ring = 0.f;
        static const float rr[3] = { UI_RING_0, UI_RING_1, UI_RING_2 };
        static const float ra[3] = { 0.09f, 0.068f, 0.046f };
        for (int k = 0; k < 3; k++)
            ring += clamp01(1.5f - fabsf(d - rr[k]) + 0.5f) * ra[k];
        ring += clamp01(2.0f - fabsf(d - UI_RIM_R) + 0.5f) * 0.35f;
        g_ring_lut[i] = ring;
    }
    g_lut_ready = 1;
}

void gfx_bg_blit(uint32_t *px, uint32_t base_col, uint32_t tint_col, int is_light)
{
    if (!g_lut_ready) lut_build();
    if (g_bg_key_light != is_light || g_bg_key_base != base_col || g_bg_key_tint != tint_col) {
        int br = (int)((base_col >> 16) & 0xFF), bgc = (int)((base_col >> 8) & 0xFF), bb = (int)(base_col & 0xFF);
        int tr = (int)((tint_col >> 16) & 0xFF), tg = (int)((tint_col >> 8) & 0xFF), tb = (int)(tint_col & 0xFF);
        for (int i = 0; i < UI_W * UI_H; i++) {
            float t = g_rad_lut[i] * (is_light ? 0.18f : 0.22f);
            float r = g_ring_lut[i];
            int rr = (int)(br + (tr - br) * t);
            int gg = (int)(bgc + (tg - bgc) * t);
            int bbb = (int)(bb + (tb - bb) * t);
            rr = (int)(rr + (tr - rr) * r);
            gg = (int)(gg + (tg - gg) * r);
            bbb = (int)(bbb + (tb - bbb) * r);
            float m = g_circle_mask[i] / 255.f;
            rr = (int)(rr * m); gg = (int)(gg * m); bbb = (int)(bbb * m);
            g_bg_cache[i] = GFX_RGB(rr < 0 ? 0 : rr > 255 ? 255 : rr,
                                    gg < 0 ? 0 : gg > 255 ? 255 : gg,
                                    bbb < 0 ? 0 : bbb > 255 ? 255 : bbb);
        }
        g_bg_key_base = base_col; g_bg_key_tint = tint_col; g_bg_key_light = is_light;
    }
    memcpy(px, g_bg_cache, sizeof g_bg_cache);
}

/* ---- core AA primitives ---- */
uint32_t gfx_blend(uint32_t dst, uint32_t src, float a)
{
    if (a >= 1.f) return src;
    if (a <= 0.f) return dst;
    int dr = (int)((dst >> 16) & 0xFF), dg = (int)((dst >> 8) & 0xFF), db = (int)(dst & 0xFF);
    int sr = (int)((src >> 16) & 0xFF), sg = (int)((src >> 8) & 0xFF), sb = (int)(src & 0xFF);
    int r = (int)(dr + (sr - dr) * a + 0.5f);
    int g = (int)(dg + (sg - dg) * a + 0.5f);
    int b = (int)(db + (sb - db) * a + 0.5f);
    return GFX_RGB(r < 0 ? 0 : r > 255 ? 255 : r, g < 0 ? 0 : g > 255 ? 255 : g, b < 0 ? 0 : b > 255 ? 255 : b);
}

void gfx_put_px(uint32_t *px, int x, int y, uint32_t col, float a)
{
    if (x < 0 || y < 0 || x >= UI_W || y >= UI_H || a <= 0.f) return;
    if (!g_lut_ready) lut_build();
    int i = y * UI_W + x;
    float m = g_circle_mask[i] / 255.f;
    if (m <= 0.f) return;
    px[i] = gfx_blend(px[i], col, a * m);
}

void gfx_fill_circle(uint32_t *px, float cx, float cy, float r, uint32_t col, float alpha)
{
    int x0 = (int)(cx - r) - 1, x1 = (int)(cx + r) + 1;
    int y0 = (int)(cy - r) - 1, y1 = (int)(cy + r) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
        float cov = clamp01(r - sqrtf(dx * dx + dy * dy) + 0.5f);
        if (cov > 0.f) gfx_put_px(px, x, y, col, alpha * cov);
    }
}

void gfx_stroke_circle(uint32_t *px, float cx, float cy, float r, float thick, uint32_t col, float alpha)
{
    float h = thick * 0.5f, ro = r + h;
    int x0 = (int)(cx - ro) - 1, x1 = (int)(cx + ro) + 1;
    int y0 = (int)(cy - ro) - 1, y1 = (int)(cy + ro) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
        float cov = clamp01(h - fabsf(sqrtf(dx * dx + dy * dy) - r) + 0.5f);
        if (cov > 0.f) gfx_put_px(px, x, y, col, alpha * cov);
    }
}

static float rrect_sdf(float x, float y, float cx, float cy, float hw, float hh, float r)
{
    float dx = fabsf(x - cx) - hw + r, dy = fabsf(y - cy) - hh + r;
    float ox = dx > 0.f ? dx : 0.f, oy = dy > 0.f ? dy : 0.f;
    return sqrtf(ox * ox + oy * oy) + fminf(fmaxf(dx, dy), 0.f) - r;
}

void gfx_fill_rrect(uint32_t *px, float x, float y, float w, float h, float r, uint32_t col, float alpha)
{
    float cx = x + w * 0.5f, cy = y + h * 0.5f;
    int x0 = (int)x - 1, x1 = (int)(x + w) + 1, y0 = (int)y - 1, y1 = (int)(y + h) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    for (int py = y0; py <= y1; py++) for (int pxx = x0; pxx <= x1; pxx++) {
        float cov = clamp01(-rrect_sdf(pxx + 0.5f, py + 0.5f, cx, cy, w * 0.5f, h * 0.5f, r) + 0.5f);
        if (cov > 0.f) gfx_put_px(px, pxx, py, col, alpha * cov);
    }
}

void gfx_stroke_rrect(uint32_t *px, float x, float y, float w, float h, float r, float thick, uint32_t col, float alpha)
{
    float cx = x + w * 0.5f, cy = y + h * 0.5f, hh = thick * 0.5f;
    int x0 = (int)x - (int)thick - 1, x1 = (int)(x + w) + (int)thick + 1;
    int y0 = (int)y - (int)thick - 1, y1 = (int)(y + h) + (int)thick + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    for (int py = y0; py <= y1; py++) for (int pxx = x0; pxx <= x1; pxx++) {
        float cov = clamp01(hh - fabsf(rrect_sdf(pxx + 0.5f, py + 0.5f, cx, cy, w * 0.5f, h * 0.5f, r)) + 0.5f);
        if (cov > 0.f) gfx_put_px(px, pxx, py, col, alpha * cov);
    }
}

void gfx_draw_line(uint32_t *px, float x0, float y0, float x1, float y1, float thick, uint32_t col, float alpha)
{
    float h = thick * 0.5f;
    int xa = (int)fminf(x0, x1) - (int)thick - 1, xb = (int)fmaxf(x0, x1) + (int)thick + 2;
    int ya = (int)fminf(y0, y1) - (int)thick - 1, yb = (int)fmaxf(y0, y1) + (int)thick + 2;
    if (xa < 0) xa = 0;
    if (ya < 0) ya = 0;
    if (xb >= UI_W) xb = UI_W - 1;
    if (yb >= UI_H) yb = UI_H - 1;
    float ex = x1 - x0, ey = y1 - y0, len2 = ex * ex + ey * ey;
    for (int y = ya; y <= yb; y++) for (int x = xa; x <= xb; x++) {
        float t = len2 > 0.f ? clamp01(((x + 0.5f - x0) * ex + (y + 0.5f - y0) * ey) / len2) : 0.f;
        float dx = x + 0.5f - (x0 + ex * t), dy = y + 0.5f - (y0 + ey * t);
        float cov = clamp01(h - sqrtf(dx * dx + dy * dy) + 0.5f);
        if (cov > 0.f) gfx_put_px(px, x, y, col, alpha * cov);
    }
}

void gfx_fill_sector(uint32_t *px, float cx, float cy, float r0, float r1, float deg0, float deg1, uint32_t col, float alpha)
{
    float d0 = fmodf(deg0, 360.f);
    if (d0 < 0.f) d0 += 360.f;
    float span = deg1 - deg0;
    if (span < 0.f) span += 360.f;
    int x0 = (int)(cx - r1) - 1, x1 = (int)(cx + r1) + 1;
    int y0 = (int)(cy - r1) - 1, y1 = (int)(cy + r1) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
        float d = sqrtf(dx * dx + dy * dy);
        float cov_r = clamp01(r1 - d + 0.5f) * clamp01(d - r0 + 0.5f);
        if (cov_r <= 0.f) continue;
        float ang = atan2f(dy, dx) * 57.2957795f;
        if (ang < 0.f) ang += 360.f;
        float rel = fmodf(ang - d0 + 720.f, 360.f);
        float edge = fminf(rel, span - rel);
        float cov_a = clamp01(edge * 3.14159265f / 180.f * d + 0.5f);
        float cov = cov_r * (span >= 359.9f ? 1.f : cov_a);
        if (cov > 0.f) gfx_put_px(px, x, y, col, alpha * cov);
    }
}

void gfx_stroke_arc(uint32_t *px, float cx, float cy, float r, float deg0, float deg1, float thick, uint32_t col, float alpha)
{
    float d0 = fmodf(deg0, 360.f);
    if (d0 < 0.f) d0 += 360.f;
    float span = deg1 - deg0;
    if (span < 0.f) span += 360.f;
    float h = thick * 0.5f, ro = r + h;
    int x0 = (int)(cx - ro) - 1, x1 = (int)(cx + ro) + 1;
    int y0 = (int)(cy - ro) - 1, y1 = (int)(cy + ro) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
        float d = sqrtf(dx * dx + dy * dy);
        float ang = atan2f(dy, dx) * 57.2957795f;
        if (ang < 0.f) ang += 360.f;
        float rel = fmodf(ang - d0 + 720.f, 360.f);
        float dist;
        if (span >= 359.9f) dist = fabsf(d - r);
        else if (rel <= span) dist = fabsf(d - r);
        else {
            float a0 = d0 * 3.14159265f / 180.f, a1 = (d0 + span) * 3.14159265f / 180.f;
            float px0 = cx + r * cosf(a0), py0 = cy + r * sinf(a0);
            float px1 = cx + r * cosf(a1), py1 = cy + r * sinf(a1);
            float dcap0 = hypotf(x + 0.5f - px0, y + 0.5f - py0);
            float dcap1 = hypotf(x + 0.5f - px1, y + 0.5f - py1);
            dist = fminf(dcap0, dcap1);
        }
        float cov = clamp01(h - dist + 0.5f);
        if (cov > 0.f) gfx_put_px(px, x, y, col, alpha * cov);
    }
}

void gfx_fill_split_btn(uint32_t *px, int is_left, float y_top, float r_outer, uint32_t col, float alpha)
{
    float cx = UI_CX, cy = UI_CY;
    float r = r_outer;
    int x0 = is_left ? 0 : 178, x1 = is_left ? 178 : UI_W - 1;
    int y0 = (int)y_top - 1, y1 = UI_H - 1;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float fx = x + 0.5f, fy = y + 0.5f;
        if (fy < y_top) continue;
        if (is_left ? fx > 178.f : fx < 182.f) continue;
        float dx = fx - cx, dy = fy - cy;
        float d = sqrtf(dx * dx + dy * dy);
        float cov = clamp01(r - d + 0.5f);
        /* top edge AA */
        cov *= clamp01(fy - y_top + 0.5f);
        /* inner vertical edge AA */
        float inner = is_left ? 178.f : 182.f;
        cov *= clamp01(is_left ? inner - fx + 0.5f : fx - inner + 0.5f);
        /* top-inner corner radius 6px */
        float ccx = is_left ? 178.f - 6.f : 182.f + 6.f;
        float ccy = y_top + 6.f;
        if (fy < ccy && (is_left ? fx > ccx : fx < ccx)) {
            float ddx = fx - ccx, ddy = fy - ccy;
            float dc = sqrtf(ddx * ddx + ddy * ddy);
            cov *= clamp01(6.f - dc + 0.5f);
        }
        if (cov > 0.f) gfx_put_px(px, x, y, col, alpha * cov);
    }
}

/* ---- rounded UTF-8 font renderer ---- */
static const rfont_t *font_of(gfx_font_id_t fid)
{
    switch (fid) {
    case GFX_F12: return &RFONT_12;
    case GFX_F14: return &RFONT_14;
    case GFX_F17: return &RFONT_17;
    case GFX_F22: return &RFONT_22;
    case GFX_F32: return &RFONT_32;
    case GFX_F46: return &RFONT_46;
    }
    return &RFONT_12;
}

int gfx_text_w(gfx_font_id_t fid, const char *s)
{
    const rfont_t *f = font_of(fid);
    int w = 0;
    const char *p = s;
    while (*p) {
        uint32_t cp = rfont_next_cp(&p);
        const rfont_glyph_t *g = rfont_find(f, cp);
        w += g->adv;
    }
    return w;
}

void gfx_draw_text(uint32_t *px, gfx_font_id_t fid, int x, int baseline_y, const char *s, uint32_t col)
{
    const rfont_t *f = font_of(fid);
    const char *p = s;
    int pen = x;
    while (*p) {
        uint32_t cp = rfont_next_cp(&p);
        const rfont_glyph_t *g = rfont_find(f, cp);
        if (g->w > 0 && g->h > 0) {
            int stride = (g->w + 1) / 2;
            for (int row = 0; row < g->h; row++) {
                int py = baseline_y - g->top + row;
                if (py < 0 || py >= UI_H) continue;
                const uint8_t *line = f->d + g->off + row * stride;
                for (int c = 0; c < g->w; c++) {
                    uint8_t byte = line[c >> 1];
                    int nib = (c & 1) ? (byte & 0xF) : (byte >> 4);
                    if (nib) gfx_put_px(px, pen + g->left + c, py, col, nib / 15.f);
                }
            }
        }
        pen += g->adv;
    }
}

void gfx_draw_text_c(uint32_t *px, gfx_font_id_t fid, int cx, int baseline_y, const char *s, uint32_t col)
{
    gfx_draw_text(px, fid, cx - gfx_text_w(fid, s) / 2, baseline_y, s, col);
}

void gfx_draw_text_trunc(uint32_t *px, gfx_font_id_t fid, int x, int baseline_y, int max_w, int centered, const char *s, uint32_t col)
{
    if (!s) return;
    if (gfx_text_w(fid, s) <= max_w) {
        if (centered) gfx_draw_text_c(px, fid, x, baseline_y, s, col);
        else gfx_draw_text(px, fid, x, baseline_y, s, col);
        return;
    }
    const rfont_t *f = font_of(fid);
    int ell_w = rfont_find(f, 0x2026u)->adv;
    char buf[128];
    size_t n = 0;
    int cur_w = 0;
    const char *p = s;
    while (*p) {
        const char *st = p;
        uint32_t cp = rfont_next_cp(&p);
        int adv = rfont_find(f, cp)->adv;
        size_t l = (size_t)(p - st);
        if (cur_w + adv > max_w - ell_w || n + l >= sizeof(buf) - 4) break;
        memcpy(buf + n, st, l);
        n += l;
        cur_w += adv;
    }
    memcpy(buf + n, "\xE2\x80\xA6", 3);
    buf[n + 3] = '\0';
    if (centered) gfx_draw_text_c(px, fid, x, baseline_y, buf, col);
    else gfx_draw_text(px, fid, x, baseline_y, buf, col);
}