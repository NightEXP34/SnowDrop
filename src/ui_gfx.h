/* SPDX-License-Identifier: MIT */
/* Snowdrop graphics layer: cached background, AA primitives, icons, rounded font. */
#ifndef SNOWDROP_UI_GFX_H
#define SNOWDROP_UI_GFX_H
#include <stdint.h>
#include "ui_tokens.h"

/* Cached LUT background */
void gfx_bg_blit(uint32_t *px, uint32_t base_col, uint32_t tint_col, int is_light);

/* Core AA primitives (clipped to circular display mask) */
uint32_t gfx_blend(uint32_t dst, uint32_t src, float a);
void gfx_put_px(uint32_t *px, int x, int y, uint32_t col, float a);
void gfx_fill_circle(uint32_t *px, float cx, float cy, float r, uint32_t col, float alpha);
void gfx_stroke_circle(uint32_t *px, float cx, float cy, float r, float thick, uint32_t col, float alpha);
void gfx_fill_rrect(uint32_t *px, float x, float y, float w, float h, float r, uint32_t col, float alpha);
void gfx_stroke_rrect(uint32_t *px, float x, float y, float w, float h, float r, float thick, uint32_t col, float alpha);
void gfx_draw_line(uint32_t *px, float x0, float y0, float x1, float y1, float thick, uint32_t col, float alpha);
void gfx_fill_sector(uint32_t *px, float cx, float cy, float r0, float r1, float deg0, float deg1, uint32_t col, float alpha);
void gfx_stroke_arc(uint32_t *px, float cx, float cy, float r, float deg0, float deg1, float thick, uint32_t col, float alpha);
void gfx_fill_split_btn(uint32_t *px, int is_left, float y_top, float r_outer, uint32_t col, float alpha);
void gfx_draw_droplet(uint32_t *px, float cx, float cy, float scale, int pct, const ui_frost_pal_t *pal);
void gfx_draw_flake(uint32_t *px, float cx, float cy, float k, uint32_t col);

/* Vector stroke icons */
typedef enum {
    GFX_ICON_DROP, GFX_ICON_STORE, GFX_ICON_APPS, GFX_ICON_FOLDER, GFX_ICON_FILE,
    GFX_ICON_GEAR, GFX_ICON_TERM, GFX_ICON_SYNC, GFX_ICON_BOX, GFX_ICON_CHECK,
    GFX_ICON_TRASH, GFX_ICON_WARN, GFX_ICON_WIFI, GFX_ICON_CHEV_L, GFX_ICON_CHEV_R,
    GFX_ICON_GAMEPAD
} gfx_icon_t;

void gfx_draw_icon(uint32_t *px, gfx_icon_t icon, float cx, float cy, float scale, uint32_t col);
void gfx_draw_wifi_status(uint32_t *px, int cx, int cy, int connected, uint32_t col_on, uint32_t col_off);
void gfx_draw_battery_status(uint32_t *px, int x, int y, int pct, int charging, uint32_t col_fg, uint32_t col_ok, uint32_t col_warn, uint32_t col_err);

/* Rounded UTF-8 font renderer */
typedef enum { GFX_F12 = 0, GFX_F14, GFX_F17, GFX_F22, GFX_F32, GFX_F46 } gfx_font_id_t;

int gfx_text_w(gfx_font_id_t fid, const char *s);
void gfx_draw_text(uint32_t *px, gfx_font_id_t fid, int x, int baseline_y, const char *s, uint32_t col);
void gfx_draw_text_c(uint32_t *px, gfx_font_id_t fid, int cx, int baseline_y, const char *s, uint32_t col);
void gfx_draw_text_trunc(uint32_t *px, gfx_font_id_t fid, int x, int baseline_y, int max_w, int centered, const char *s, uint32_t col);

#endif /* SNOWDROP_UI_GFX_H */
