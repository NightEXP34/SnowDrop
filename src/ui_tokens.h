/* SPDX-License-Identifier: MIT */
/* Snowdrop UI design tokens: pixel format, layout constants, frost palettes. */
#ifndef SNOWDROP_UI_TOKENS_H
#define SNOWDROP_UI_TOKENS_H
#include <stdint.h>

#define GFX_RGB(r, g, b) (0xFF000000u | ((uint32_t)(r) << 16) | ((uint32_t)(g) << 8) | (uint32_t)(b))

/* Layout constants (360x360 circular display) */
#define UI_W 360
#define UI_H 360
#define UI_CX 180.0f
#define UI_CY 180.0f
#define UI_R 179.5f
#define UI_RING_0 84.0f
#define UI_RING_1 122.0f
#define UI_RING_2 152.0f
#define UI_RIM_R 178.0f
#define UI_MENU_R0 64.0f
#define UI_MENU_R1 176.0f
#define UI_MENU_HUB_R 60.0f
#define UI_MENU_ARC_R 171.0f
#define UI_SPLIT_Y 236

typedef struct {
    int is_light;
    uint32_t bg, sector, sector_hi, hub_bg, panel, panel2, text, text_inv,
             snow, mute, ok, ok_bg, warn, warn_bg, red, red_bg;
    uint32_t tint_default, tint_drop, tint_store, tint_apps, tint_files,
             tint_done, tint_error;
    uint32_t drop_shell, drop_fill, drop_stroke, drop_hi;
} ui_frost_pal_t;

extern const ui_frost_pal_t UI_FROST_DARK;
extern const ui_frost_pal_t UI_FROST_LIGHT;

#endif /* SNOWDROP_UI_TOKENS_H */
