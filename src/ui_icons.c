/* SPDX-License-Identifier: MIT */
/* Snowdrop icons: droplet gauge, snowflake, vector stroke icons, status widgets. */
#include <math.h>
#include "ui_gfx.h"

static float clamp01f(float v) { return v < 0.f ? 0.f : (v > 1.f ? 1.f : v); }

/* Smooth teardrop SDF: circle r=42 centered at (0,16), tangent cone to tip (0,-58). */
static float drop_sdf(float lx, float ly)
{
    const float R = 42.f, CY = 16.f, TIP = -58.f;
    float px = fabsf(lx);
    float sin_t = R / (CY - TIP); /* 42/74 */
    float cos_t = sqrtf(1.f - sin_t * sin_t);
    float tx = R * cos_t, ty = CY - R * sin_t;
    if (ly >= ty)
        return sqrtf(px * px + (ly - CY) * (ly - CY)) - R;
    /* Segment from (tx, ty) to (0, TIP) */
    float ex = -tx, ey = TIP - ty;
    float t = ((px - tx) * ex + (ly - ty) * ey) / (ex * ex + ey * ey);
    if (t < 0.f) t = 0.f;
    if (t > 1.f) t = 1.f;
    float dx = px - (tx + ex * t), dy = ly - (ty + ey * t);
    float d = sqrtf(dx * dx + dy * dy);
    /* Signed: negative when inside the cone */
    float half_w = (ly > TIP) ? tx * (ly - TIP) / (ty - TIP) : -1.f;
    return (ly >= TIP && px <= half_w) ? -d : d;
}

void gfx_draw_droplet(uint32_t *px, float cx, float cy, float scale, int pct, const ui_frost_pal_t *pal)
{
    if (scale <= 0.001f) return;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    float s = scale;
    float inv = 1.f / s;
    int x0 = (int)(cx - 60.f * s) - 1, x1 = (int)(cx + 60.f * s) + 1;
    int y0 = (int)(cy - 60.f * s) - 1, y1 = (int)(cy + 60.f * s) + 1;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= UI_W) x1 = UI_W - 1;
    if (y1 >= UI_H) y1 = UI_H - 1;
    float lvl = 58.f - 116.f * (float)pct / 100.f;
    for (int y = y0; y <= y1; y++) for (int x = x0; x <= x1; x++) {
        float lx = (x + 0.5f - cx) * inv, ly = (y + 0.5f - cy) * inv;
        float sdf = drop_sdf(lx, ly);
        float cov = clamp01f(-sdf + 0.5f);
        if (cov > 0.f) gfx_put_px(px, x, y, pal->drop_shell, cov);
        float wave = lvl + 3.0f * sinf((lx + 12.f) * 0.14f);
        if (ly >= wave) {
            float covf = clamp01f(-sdf + 0.5f) * clamp01f(ly - wave + 0.5f);
            if (covf > 0.f) gfx_put_px(px, x, y, pal->drop_fill, covf);
        }
        float covo = clamp01f(1.3f - fabsf(sdf) + 0.5f);
        if (covo > 0.f) gfx_put_px(px, x, y, pal->drop_stroke, covo);
    }
    /* smooth curved highlight arc inside top-left */
    gfx_stroke_arc(px, cx - 14.f * s, cy + 10.f * s, 26.f * s, 190.f, 250.f, 3.f * s, pal->drop_hi, 0.85f);
}

void gfx_draw_flake(uint32_t *px, float cx, float cy, float k, uint32_t col)
{
    static const int pat[11][11] = {
        {0,0,0,0,0,1,0,0,0,0,0},
        {1,0,0,0,1,1,1,0,0,0,1},
        {0,1,0,0,0,1,0,0,0,1,0},
        {0,0,1,0,1,1,1,0,1,0,0},
        {0,0,0,1,1,1,1,1,0,0,0},
        {1,1,1,1,1,1,1,1,1,1,1},
        {0,0,0,1,1,1,1,1,0,0,0},
        {0,0,1,0,1,1,1,0,1,0,0},
        {0,1,0,0,0,1,0,0,0,1,0},
        {1,0,0,0,1,1,1,0,0,0,1},
        {0,0,0,0,0,1,0,0,0,0,0},
    };
    for (int r = 0; r < 11; r++) for (int c = 0; c < 11; c++)
        if (pat[r][c])
            gfx_fill_rrect(px, cx + (c - 5.5f) * k, cy + (r - 5.5f) * k,
                           fmaxf(1.f, k - 0.8f), fmaxf(1.f, k - 0.8f), 0.f, col, 1.f);
}

void gfx_draw_icon(uint32_t *px, gfx_icon_t icon, float cx, float cy, float scale, uint32_t col)
{
    float s = scale * 10.f; /* half-size of icon box */
    switch (icon) {
    case GFX_ICON_DROP:
        gfx_draw_line(px, cx, cy - 12.f * scale, cx, cy + 5.f * scale, 2.4f * scale, col, 1.f);
        gfx_draw_line(px, cx - 7.f * scale, cy - 2.f * scale, cx, cy + 5.f * scale, 2.4f * scale, col, 1.f);
        gfx_draw_line(px, cx, cy + 5.f * scale, cx + 7.f * scale, cy - 2.f * scale, 2.4f * scale, col, 1.f);
        gfx_draw_line(px, cx - 11.f * scale, cy + 11.f * scale, cx + 11.f * scale, cy + 11.f * scale, 2.4f * scale, col, 1.f);
        break;
    case GFX_ICON_STORE:
        gfx_draw_line(px, cx - 11.f * scale, cy - 5.f * scale, cx + 11.f * scale, cy - 5.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx + 11.f * scale, cy - 5.f * scale, cx + 9.f * scale, cy + 12.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx + 9.f * scale, cy + 12.f * scale, cx - 9.f * scale, cy + 12.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx - 9.f * scale, cy + 12.f * scale, cx - 11.f * scale, cy - 5.f * scale, 2.2f * scale, col, 1.f);
        gfx_stroke_arc(px, cx, cy - 5.f * scale, 5.f * scale, 180.f, 360.f, 2.2f * scale, col, 1.f);
        break;
    case GFX_ICON_APPS: {
        static const float gx[4] = { -11.f, 2.f, -11.f, 2.f };
        static const float gy[4] = { -11.f, -11.f, 2.f, 2.f };
        for (int i = 0; i < 4; i++)
            gfx_stroke_rrect(px, cx + gx[i] * scale, cy + gy[i] * scale,
                             9.f * scale, 9.f * scale, 2.5f * scale, 2.2f * scale, col, 1.f);
        break;
    }
    case GFX_ICON_FOLDER:
        gfx_draw_line(px, cx - 12.f * scale, cy - 9.f * scale, cx - 3.f * scale, cy - 9.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx - 3.f * scale, cy - 9.f * scale, cx, cy - 5.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx, cy - 5.f * scale, cx + 12.f * scale, cy - 5.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx + 12.f * scale, cy - 5.f * scale, cx + 12.f * scale, cy + 10.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx + 12.f * scale, cy + 10.f * scale, cx - 12.f * scale, cy + 10.f * scale, 2.2f * scale, col, 1.f);
        gfx_draw_line(px, cx - 12.f * scale, cy + 10.f * scale, cx - 12.f * scale, cy - 9.f * scale, 2.2f * scale, col, 1.f);
        break;
    case GFX_ICON_FILE:
        gfx_stroke_rrect(px, cx - s * 0.65f, cy - s, s * 1.3f, s * 2.f, 3.f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.3f, cy - s * 0.3f, cx + s * 0.3f, cy - s * 0.3f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.3f, cy + s * 0.2f, cx + s * 0.3f, cy + s * 0.2f, 2.f, col, 1.f);
        break;
    case GFX_ICON_GEAR:
        gfx_stroke_circle(px, cx, cy, s * 0.55f, 2.5f, col, 1.f);
        for (int i = 0; i < 8; i++) {
            float a = i * 3.14159265f / 4.f;
            gfx_draw_line(px, cx + cosf(a) * s * 0.6f, cy + sinf(a) * s * 0.6f,
                          cx + cosf(a) * s * 0.95f, cy + sinf(a) * s * 0.95f, 2.5f, col, 1.f);
        }
        break;
    case GFX_ICON_TERM:
        gfx_stroke_rrect(px, cx - s, cy - s * 0.8f, s * 2.f, s * 1.6f, 3.f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.6f, cy - s * 0.3f, cx - s * 0.2f, cy, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.2f, cy, cx - s * 0.6f, cy + s * 0.3f, 2.f, col, 1.f);
        gfx_draw_line(px, cx + s * 0.05f, cy + s * 0.35f, cx + s * 0.6f, cy + s * 0.35f, 2.f, col, 1.f);
        break;
    case GFX_ICON_SYNC:
        gfx_stroke_arc(px, cx, cy, s * 0.7f, 200.f, 340.f, 2.5f, col, 1.f);
        gfx_stroke_arc(px, cx, cy, s * 0.7f, 20.f, 160.f, 2.5f, col, 1.f);
        gfx_draw_line(px, cx + s * 0.55f, cy - s * 0.55f, cx + s * 0.95f, cy - s * 0.35f, 2.5f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.55f, cy + s * 0.55f, cx - s * 0.95f, cy + s * 0.35f, 2.5f, col, 1.f);
        break;
    case GFX_ICON_BOX:
        gfx_stroke_rrect(px, cx - s * 0.85f, cy - s * 0.85f, s * 1.7f, s * 1.7f, 3.f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.85f, cy - s * 0.2f, cx + s * 0.85f, cy - s * 0.2f, 2.f, col, 1.f);
        break;
    case GFX_ICON_CHECK:
        gfx_draw_line(px, cx - s * 0.7f, cy, cx - s * 0.15f, cy + s * 0.55f, 3.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.15f, cy + s * 0.55f, cx + s * 0.8f, cy - s * 0.6f, 3.f, col, 1.f);
        break;
    case GFX_ICON_TRASH:
        gfx_stroke_rrect(px, cx - s * 0.6f, cy - s * 0.5f, s * 1.2f, s * 1.4f, 2.f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.85f, cy - s * 0.5f, cx + s * 0.85f, cy - s * 0.5f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.3f, cy - s * 0.8f, cx + s * 0.3f, cy - s * 0.8f, 2.f, col, 1.f);
        break;
    case GFX_ICON_WARN:
        gfx_draw_line(px, cx, cy - s, cx - s, cy + s * 0.8f, 2.5f, col, 1.f);
        gfx_draw_line(px, cx, cy - s, cx + s, cy + s * 0.8f, 2.5f, col, 1.f);
        gfx_draw_line(px, cx - s, cy + s * 0.8f, cx + s, cy + s * 0.8f, 2.5f, col, 1.f);
        gfx_draw_line(px, cx, cy - s * 0.35f, cx, cy + s * 0.2f, 2.5f, col, 1.f);
        gfx_fill_circle(px, cx, cy + s * 0.5f, 1.5f, col, 1.f);
        break;
    case GFX_ICON_WIFI:
        for (int i = 0; i < 3; i++)
            gfx_stroke_arc(px, cx, cy + s * 0.6f, s * (0.35f + i * 0.35f), 225.f, 315.f, 2.f, col, 1.f);
        gfx_fill_circle(px, cx, cy + s * 0.6f, 2.f, col, 1.f);
        break;
    case GFX_ICON_CHEV_L:
        gfx_draw_line(px, cx + s * 0.4f, cy - s * 0.7f, cx - s * 0.4f, cy, 3.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.4f, cy, cx + s * 0.4f, cy + s * 0.7f, 3.f, col, 1.f);
        break;
    case GFX_ICON_CHEV_R:
        gfx_draw_line(px, cx - s * 0.4f, cy - s * 0.7f, cx + s * 0.4f, cy, 3.f, col, 1.f);
        gfx_draw_line(px, cx + s * 0.4f, cy, cx - s * 0.4f, cy + s * 0.7f, 3.f, col, 1.f);
        break;
    case GFX_ICON_GAMEPAD:
        gfx_stroke_rrect(px, cx - s, cy - s * 0.5f, s * 2.f, s, s * 0.45f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.55f, cy - s * 0.2f, cx - s * 0.55f, cy + s * 0.2f, 2.f, col, 1.f);
        gfx_draw_line(px, cx - s * 0.75f, cy, cx - s * 0.35f, cy, 2.f, col, 1.f);
        gfx_fill_circle(px, cx + s * 0.45f, cy - s * 0.15f, 2.f, col, 1.f);
        gfx_fill_circle(px, cx + s * 0.7f, cy + s * 0.15f, 2.f, col, 1.f);
        break;
    }
}

void gfx_draw_wifi_status(uint32_t *px, int cx, int cy, int connected, uint32_t col_on, uint32_t col_off)
{
    uint32_t col = connected ? col_on : col_off;
    float a = connected ? 1.f : 0.5f;
    for (int i = 0; i < 3; i++)
        gfx_stroke_arc(px, cx, cy + 4.f, 3.5f + i * 3.f, 225.f, 315.f, 1.8f, col, a);
    gfx_fill_circle(px, cx, cy + 4.f, 1.5f, col, a);
    if (!connected)
        gfx_draw_line(px, cx - 7, cy - 7, cx + 7, cy + 9, 2.f, col_off, 0.9f);
}

void gfx_draw_battery_status(uint32_t *px, int x, int y, int pct, int charging, uint32_t col_fg, uint32_t col_ok, uint32_t col_warn, uint32_t col_err)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    uint32_t col = pct >= 30 ? col_ok : (pct >= 15 ? col_warn : col_err);
    gfx_stroke_rrect(px, x, y, 22, 11, 2.0f, 1.5f, col_fg, 0.9f);
    gfx_fill_rrect(px, x + 23, y + 3, 2, 5, 1, col_fg, 0.9f);
    int w = (int)(18 * pct / 100.f);
    if (w > 0) gfx_fill_rrect(px, x + 2, y + 2, w, 7, 1.0f, col, 1.f);
    if (charging) {
        gfx_draw_line(px, x + 13, y - 2, x + 9, y + 5, 2.f, col_fg, 1.f);
        gfx_draw_line(px, x + 9, y + 5, x + 13, y + 5, 2.f, col_fg, 1.f);
        gfx_draw_line(px, x + 13, y + 5, x + 9, y + 13, 2.f, col_fg, 1.f);
    }
}