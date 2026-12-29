/* SPDX-License-Identifier: MIT */
/* Snowdrop Frost UI Stage 3A-1: Store/My Apps carousel, Files, File actions,
 * and Setup screens for the circular 360x360 disc display. */
#include <math.h>
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include "ui_frost.h"
#include "ui_gfx.h"
#include "wifi_mgr.h"

#include <stdio.h>
#include <string.h>

/* ---------- Store & My Apps carousel ---------- */

void frost_screen_carousel(uint32_t *px, const sd_ui_state_t *ui,
                           const ui_frost_pal_t *pal, int is_apps)
{
    gfx_bg_blit(px, pal->bg, is_apps ? pal->tint_apps : pal->tint_store, pal->is_light);

    /* Top back pill */
    gfx_fill_rrect(px, 124.f, 14.f, 112.f, 34.f, 17.f, pal->panel2, 0.9f);
    gfx_draw_text_c(px, GFX_F14, 180, 37, is_apps ? "My Apps  \xC3\x97" : "Store  \xC3\x97",
                    pal->text);

    /* Counter */
    int idx = is_apps ? ui->app_idx : ui->store_sel;
    int total = is_apps ? ui->app_total : ui->store_count;
    if (idx < 0) idx = 0;
    if (total < 0) total = 0;
    if (idx >= total) idx = total > 0 ? total - 1 : 0;
    char cbuf[24];
    snprintf(cbuf, sizeof(cbuf), "%d of %d", total > 0 ? idx + 1 : 0, total);
    gfx_draw_text_c(px, GFX_F12, 180, 62, cbuf, pal->mute);

    /* Center icon card */
    uint32_t accent = is_apps ? pal->tint_apps : pal->tint_store;
    gfx_fill_rrect(px, 132.f, 72.f, 96.f, 96.f, 26.f, pal->panel, 0.95f);
    gfx_stroke_rrect(px, 132.f, 72.f, 96.f, 96.f, 26.f, 1.5f, accent, 0.8f);
    gfx_icon_t icon = GFX_ICON_STORE;
    if (is_apps) {
        icon = GFX_ICON_GAMEPAD;
    } else if (ui->store_sel >= 0 && ui->store_sel < ui->store_count) {
        uint8_t k = ui->store_items[ui->store_sel].icon_kind;
        icon = (k == 0) ? GFX_ICON_TERM : (k == 1) ? GFX_ICON_SYNC
             : (k == 2) ? GFX_ICON_GAMEPAD : GFX_ICON_STORE;
    }
    gfx_draw_icon(px, icon, 180.f, 120.f, 1.6f, accent);

    /* Left/right chevron circles */
    gfx_fill_circle(px, 52.f, 120.f, 26.f, pal->panel2, 0.9f);
    gfx_draw_icon(px, GFX_ICON_CHEV_L, 52.f, 120.f, 1.1f, pal->text);
    gfx_fill_circle(px, 308.f, 120.f, 26.f, pal->panel2, 0.9f);
    gfx_draw_icon(px, GFX_ICON_CHEV_R, 308.f, 120.f, 1.1f, pal->text);

    /* Title + subtitle */
    const char *title, *sub;
    char sub_buf[48];
    if (is_apps) {
        title = ui->app_name[0] ? ui->app_name : "App";
        if (ui->app_is_self)
            snprintf(sub_buf, sizeof(sub_buf), "v%s  ·  Self", SNOWDROP_VERSION);
        else
            snprintf(sub_buf, sizeof(sub_buf), "%s", ui->app_meta[0] ? ui->app_meta : "Installed");
        sub = sub_buf;
    } else {
        const sd_store_item_t *it = (ui->store_sel >= 0 && ui->store_sel < ui->store_count)
                                    ? &ui->store_items[ui->store_sel] : NULL;
        title = (it && it->name[0]) ? it->name : "Add apps";
        if (it)
            snprintf(sub_buf, sizeof(sub_buf), "%s%s", it->author,
                     it->verified ? "  ·  Verified" : "");
        else
            snprintf(sub_buf, sizeof(sub_buf), "Search GitHub");
        sub = sub_buf;
    }
    gfx_draw_text_trunc(px, GFX_F22, 180, 198, 280, 1, title, pal->text);
    gfx_draw_text_trunc(px, GFX_F14, 180, 220, 280, 1, sub, pal->mute);

    /* Bottom split buttons */
    gfx_fill_split_btn(px, 1, 236.f, 178.f, accent, 1.0f);
    gfx_fill_split_btn(px, 0, 236.f, 178.f, pal->panel2, 1.0f);
    if (is_apps) {
        gfx_draw_text_c(px, GFX_F17, 96, 272, "Update", pal->text_inv);
        gfx_draw_text_c(px, GFX_F17, 264, 272,
                        ui->app_is_self ? "Protected" : "Remove", pal->text);
    } else {
        int on_disc = ui->store_sel < ui->store_count &&
                      ui->store_items[ui->store_sel].on_disc;
        gfx_draw_text_c(px, GFX_F17, 96, 272, on_disc ? "Reinstall" : "Download", pal->text_inv);
        gfx_draw_text_c(px, GFX_F17, 264, 272, "Add apps", pal->text);
    }
}

/* ---------- Files ---------- */

void frost_screen_files(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_files, pal->is_light);

    /* Header */
    const char *hdr = ui->files_moving ? "Move to" : (ui->files_select_mode ? "Select" : "Files");
    gfx_draw_text_c(px, GFX_F22, 180, 36, hdr, pal->text);
    if (ui->files_select_mode && ui->files_sel_count > 0) {
        char sbuf[24];
        snprintf(sbuf, sizeof(sbuf), "%d selected", ui->files_sel_count);
        gfx_draw_text_c(px, GFX_F12, 180, 52, sbuf, pal->mute);
    }

    /* 3 curved-inset rows */
    for (int k = 0; k < 3; k++) {
        int i = ui->files_scroll + k;
        if (i >= ui->files_count) break;
        const sd_file_item_t *it = &ui->files_items[i];
        float x = (k == 1) ? 22.f : 36.f;
        float y = 54.f + k * 64.f;
        int sel = (i == ui->files_sel);
        gfx_fill_rrect(px, x, y, 360.f - 2.f * x, 56.f, 18.f,
                       sel ? pal->panel : pal->panel2, sel ? 0.95f : 0.75f);
        if (sel)
            gfx_stroke_rrect(px, x, y, 360.f - 2.f * x, 56.f, 18.f, 1.5f, pal->tint_files, 0.9f);
        gfx_icon_t ic = it->is_dir ? GFX_ICON_FOLDER : GFX_ICON_FILE;
        gfx_draw_icon(px, ic, x + 30.f, y + 28.f, 1.0f, it->locked ? pal->warn : pal->tint_files);
        gfx_draw_text_trunc(px, GFX_F14, x + 56, y + 34, 200, 0, it->name, pal->text);
        if (ui->files_select_mode) {
            gfx_stroke_circle(px, 360.f - x - 26.f, y + 28.f, 11.f, 1.5f, pal->mute, 1.0f);
            if (it->selected)
                gfx_draw_icon(px, GFX_ICON_CHECK, 360.f - x - 26.f, y + 28.f, 0.8f, pal->ok);
        }
    }

    /* Right scroll arc (centered on disc rim, dynamic thumb when >3 items) */
    if (ui->files_count > 3) {
        gfx_stroke_arc(px, 180.f, 180.f, 170.f, -30.f, 30.f, 4.f, pal->panel2, 0.75f);
        float vis_frac = 3.f / (float)ui->files_count;
        float thumb_span = 60.f * vis_frac;
        if (thumb_span < 10.f) thumb_span = 10.f;
        int max_sc = ui->files_count - 3;
        float frac = max_sc > 0 ? (float)ui->files_scroll / (float)max_sc : 0.f;
        if (frac < 0.f) frac = 0.f;
        if (frac > 1.f) frac = 1.f;
        float t0 = -30.f + (60.f - thumb_span) * frac;
        gfx_stroke_arc(px, 180.f, 180.f, 170.f, t0, t0 + thumb_span, 4.f, pal->tint_files, 0.95f);
    }

    /* Optional toast pill above bottom buttons (no overlap with Back pill) */
    if (ui->files_toast[0]) {
        gfx_fill_rrect(px, 90.f, 238.f, 180.f, 22.f, 11.f, pal->ok_bg, 0.95f);
        gfx_draw_text_c(px, GFX_F12, 180, 253, ui->files_toast, pal->ok);
    }

    /* Bottom pills */
    if (ui->files_moving) {
        gfx_fill_rrect(px, 62.f, 264.f, 112.f, 38.f, 19.f, pal->tint_files, 1.0f);
        gfx_draw_text_c(px, GFX_F14, 118, 289, "Move here", pal->text_inv);
        gfx_fill_rrect(px, 186.f, 264.f, 112.f, 38.f, 19.f, pal->panel2, 1.0f);
        gfx_draw_text_c(px, GFX_F14, 242, 289, "Cancel", pal->text);
    } else if (ui->files_select_mode) {
        char dbuf[24];
        if (ui->files_sel_count > 0)
            snprintf(dbuf, sizeof(dbuf), "Delete (%d)", ui->files_sel_count);
        else
            snprintf(dbuf, sizeof(dbuf), "Select all");
        gfx_fill_rrect(px, 62.f, 264.f, 112.f, 38.f, 19.f,
                       ui->files_sel_count > 0 ? pal->red : pal->tint_files, 1.0f);
        gfx_draw_text_c(px, GFX_F14, 118, 289, dbuf, pal->text_inv);
        gfx_fill_rrect(px, 186.f, 264.f, 112.f, 38.f, 19.f, pal->panel2, 1.0f);
        gfx_draw_text_c(px, GFX_F14, 242, 289, "Cancel", pal->text);
    } else {
        gfx_fill_rrect(px, 62.f, 264.f, 112.f, 38.f, 19.f, pal->tint_files, 1.0f);
        gfx_draw_text_c(px, GFX_F14, 118, 289, "Select", pal->text_inv);
        gfx_fill_rrect(px, 186.f, 264.f, 112.f, 38.f, 19.f, pal->panel2, 1.0f);
        gfx_draw_text_c(px, GFX_F14, 242, 289, "+ Folder", pal->text);
    }

    /* Back pill */
    gfx_fill_rrect(px, 132.f, 310.f, 96.f, 34.f, 17.f, pal->panel2, 0.95f);
    gfx_draw_text_c(px, GFX_F14, 180, 333, "Back", pal->text);
}

/* ---------- File actions (annular sectors) ---------- */

void frost_screen_fileact(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_files, pal->is_light);

    int locked = ui->files_act_locked != 0;
    /* Rename 181..269, Move 271..359, Delete/Protected 1..179 */
    gfx_fill_sector(px, 180.f, 180.f, 60.f, 176.f, 181.f, 269.f,
                    locked ? pal->sector : pal->panel, 0.9f);
    gfx_fill_sector(px, 180.f, 180.f, 60.f, 176.f, 271.f, 359.f,
                    locked ? pal->sector : pal->panel2, 0.9f);
    gfx_fill_sector(px, 180.f, 180.f, 60.f, 176.f, 1.f, 179.f,
                    locked ? pal->sector : pal->red_bg, 0.9f);
    gfx_stroke_arc(px, 180.f, 180.f, 171.f, 185.f, 265.f, 5.f, pal->tint_files, locked ? 0.3f : 1.f);
    gfx_stroke_arc(px, 180.f, 180.f, 171.f, 275.f, 355.f, 5.f, pal->tint_files, locked ? 0.3f : 1.f);
    gfx_stroke_arc(px, 180.f, 180.f, 171.f, 10.f, 170.f, 5.f, locked ? pal->warn : pal->red, 1.f);

    /* Top-Left: Rename (181..269, center 225, r=114) */
    float rad1 = 225.f * (float)M_PI / 180.f;
    float x1 = 180.f + 114.f * cosf(rad1);
    float y1 = 180.f + 114.f * sinf(rad1);
    gfx_draw_icon(px, GFX_ICON_FILE, x1, y1 - 17.f, 1.1f, locked ? pal->mute : pal->text);
    gfx_draw_text_c(px, GFX_F14, (int)x1, (int)(y1 + 24.f), "Rename", locked ? pal->mute : pal->text);

    /* Top-Right: Move (271..359, center 315, r=114) */
    float rad2 = 315.f * (float)M_PI / 180.f;
    float x2 = 180.f + 114.f * cosf(rad2);
    float y2 = 180.f + 114.f * sinf(rad2);
    gfx_draw_icon(px, GFX_ICON_FOLDER, x2, y2 - 17.f, 1.1f, locked ? pal->mute : pal->text);
    gfx_draw_text_c(px, GFX_F14, (int)x2, (int)(y2 + 24.f), "Move", locked ? pal->mute : pal->text);

    /* Bottom: Delete/Protected (1..179, center 90, r=114) */
    float rad3 = 90.f * (float)M_PI / 180.f;
    float x3 = 180.f + 114.f * cosf(rad3);
    float y3 = 180.f + 114.f * sinf(rad3);
    gfx_draw_icon(px, locked ? GFX_ICON_WARN : GFX_ICON_TRASH, x3, y3 - 17.f, 1.1f,
                  locked ? pal->warn : pal->red);
    gfx_draw_text_c(px, GFX_F14, (int)x3, (int)(y3 + 24.f),
                    locked ? "Protected" : "Delete",
                    locked ? pal->warn : pal->red);

    /* Center back circle */
    gfx_fill_circle(px, 180.f, 180.f, 54.f, pal->snow, 0.95f);
    gfx_draw_text_trunc(px, GFX_F14, 180, 178, 92, 1,
                        ui->files_act_name[0] ? ui->files_act_name : "Item", pal->text_inv);
    gfx_draw_text_c(px, GFX_F12, 180, 198, "back", pal->text_inv);
}

/* ---------- Setup ---------- */

void frost_screen_settings(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_default, pal->is_light);
    gfx_draw_text_c(px, GFX_F22, 180, 40, "Setup", pal->text);

    static const float ys[3] = { 54.f, 114.f, 174.f };
    static const char *labels[3] = { "UI Style", "Appearance", "Update" };
    static const char *vals[3] = { "Frost", "Dark", "Check" };
    char vbuf[16];
    if (ui->srv.theme == SD_THEME_JOY) snprintf(vbuf, sizeof(vbuf), "Light");
    for (int k = 0; k < 3; k++) {
        int sel = (ui->settings_sel == k);
        gfx_fill_rrect(px, 34.f, ys[k], 292.f, 52.f, 18.f,
                       sel ? pal->panel : pal->panel2, sel ? 0.95f : 0.75f);
        if (sel)
            gfx_stroke_rrect(px, 34.f, ys[k], 292.f, 52.f, 18.f, 1.5f, pal->tint_drop, 0.9f);
        gfx_draw_text(px, GFX_F14, 52, (int)ys[k] + 32, labels[k], pal->text);
        const char *v = vals[k];
        if (k == 1 && ui->srv.theme == SD_THEME_JOY) v = vbuf;
        gfx_draw_text_c(px, GFX_F14, 288, (int)ys[k] + 32, v, pal->mute);
    }

    /* Storage + OS line */
    char free_s[24], line[64];
    ui_frost_fmt_bytes(ui->srv.sd_free, free_s, sizeof(free_s));
    snprintf(line, sizeof(line), "%s free  ·  %s", free_s,
             os_is_diskos() ? "diskOS" : "Stock OS");
    gfx_draw_text_c(px, GFX_F12, 180, 252, line, pal->mute);

    /* Back pill */
    gfx_fill_rrect(px, 132.f, 276.f, 96.f, 38.f, 19.f, pal->panel2, 0.95f);
    gfx_draw_text_c(px, GFX_F17, 180, 301, "Back", pal->text);
}