/* SPDX-License-Identifier: MIT */
/* Snowdrop Frost UI (Stage 2B): annular menu, offline screen, transfer screen. */
#ifndef SNOWDROP_UI_FROST_H
#define SNOWDROP_UI_FROST_H

#include <stddef.h>
#include <stdint.h>
#include "ui_disc.h"
#include "ui_tokens.h"

/* Render the Frost skin for `ui`. Returns 1 if the view was rendered,
 * 0 to fall back to the Classic renderer (views not yet ported in Stage 2). */
int ui_frost_render(sd_ui_fb_t *fb, const sd_ui_state_t *ui);

/* Stage 3A-1 screens. */
void frost_screen_carousel(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal, int is_apps);
void frost_screen_files(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_fileact(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_settings(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);

/* Stage 3A-2 screens. */
void frost_screen_drop(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_qr(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_keyboard(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_search(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_confirm(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_done(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);
void frost_screen_error(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal);

/* Shared formatting helpers (usable across Stage 2 & Stage 3). */
void ui_frost_fmt_bytes(uint64_t b, char *out, size_t cap);
void ui_frost_fmt_speed(uint64_t bps, char *out, size_t cap);

#endif /* SNOWDROP_UI_FROST_H */