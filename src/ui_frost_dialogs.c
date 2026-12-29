/* SPDX-License-Identifier: MIT */
/* Snowdrop Frost UI Stage 3A-2: Drop, QR full, Keyboard, Search, Confirm,
 * Done and Error screens for the circular 360x360 disc display. */
#include "ui_frost.h"
#include "ui_gfx.h"
#include "qr_mini.h"
#include "wifi_mgr.h"

#include <stdio.h>
#include <string.h>

/* ---------- shared helpers ---------- */

static void frost_url(char *out, size_t cap, const sd_ui_state_t *ui)
{
    snprintf(out, cap, "http://%s:%d/", ui->srv.ip, ui->srv.port);
}

/* White rounded QR box with crisp integer modules, quiet=8 px padding. */
static void frost_qr_box(uint32_t *px, float x, float y, float sz, float r,
                         const char *url, const ui_frost_pal_t *pal)
{
    gfx_fill_rrect(px, x, y, sz, sz, r, 0xFFFFFFFFu, 1.0f);
    uint8_t grid[QR_MAX_SIZE * QR_MAX_SIZE];
    int qsz = 0;
    if (qr_encode(url, grid, &qsz) == 0 && qsz > 0) {
        int box = (int)sz;
        int mod = (box - 16) / qsz; /* quiet=8 px each side */
        if (mod < 2) mod = 2;
        int total = qsz * mod;
        int ox = (int)x + (box - total) / 2;
        int oy = (int)y + (box - total) / 2;
        for (int row = 0; row < qsz; row++)
            for (int col = 0; col < qsz; col++)
                if (grid[row * qsz + col])
                    gfx_fill_rrect(px, (float)(ox + col * mod), (float)(oy + row * mod),
                                   (float)mod, (float)mod, 0.f, 0xFF0A141Du, 1.0f);
    }
    (void)pal;
}

/* ---------- Screen: Drop (scan to send) ---------- */

void frost_screen_drop(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_drop, pal->is_light);

    gfx_draw_text_c(px, GFX_F14, 180, 38, "Scan to send files", pal->mute);

    char url[96];
    frost_url(url, sizeof(url), ui);
    frost_qr_box(px, 108.f, 58.f, 144.f, 14.f, url, pal);

    char addr[64];
    snprintf(addr, sizeof(addr), "%s:%d", ui->srv.ip, ui->srv.port);
    gfx_draw_text_c(px, GFX_F14, 180, 226, addr, pal->snow);

    /* PIN pill */
    gfx_fill_rrect(px, 82.f, 240.f, 196.f, 50.f, 25.f, pal->panel2, 1.0f);
    gfx_draw_text(px, GFX_F12, 110, 270, "PIN", pal->mute);
    gfx_draw_text_c(px, GFX_F22, 206, 274, ui->srv.pin[0] ? ui->srv.pin : "----", pal->text);

    /* Back pill */
    gfx_fill_rrect(px, 130.f, 304.f, 100.f, 36.f, 18.f, pal->panel2, 1.0f);
    gfx_draw_text_c(px, GFX_F14, 180, 328, "Back", pal->text);
}

/* ---------- Screen: QR full ---------- */

void frost_screen_qr(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_drop, pal->is_light);

    char url[96];
    frost_url(url, sizeof(url), ui);
    frost_qr_box(px, 72.f, 66.f, 216.f, 18.f, url, pal);

    gfx_draw_text_c(px, GFX_F12, 180, 326, "Tap to close", pal->mute);
}

/* ---------- Screen: Keyboard ---------- */

typedef struct {
    int x, y, w, h;
    const char *label;
    int kind; /* 1=char, 2=backspace, 3=toggle sym, 4=submit */
} frost_kbd_key_t;

/* Mirrors build_kbd_layout() in ui_disc.c exactly for touch alignment. */
static int frost_kbd_layout(int sym, frost_kbd_key_t *keys)
{
    int n = 0;
    const char *r1 = sym ? "1234567890" : "QWERTYUIOP";
    const char *r2 = sym ? "@#$_&-+()"  : "ASDFGHJKL";
    const char *r3 = sym ? "/:;?!_~"    : "ZXCVBNM";
    static char lbl[26][4];

    for (int i = 0; i < 10; i++) {
        snprintf(lbl[i], sizeof(lbl[i]), "%c", r1[i]);
        keys[n++] = (frost_kbd_key_t){ 22 + i * 32, 114, 28, 34, lbl[i], 1 };
    }
    for (int i = 0; i < 9; i++) {
        snprintf(lbl[10 + i], sizeof(lbl[10 + i]), "%c", r2[i]);
        keys[n++] = (frost_kbd_key_t){ 29 + i * 34, 154, 30, 34, lbl[10 + i], 1 };
    }
    keys[n++] = (frost_kbd_key_t){ 30, 194, 36, 34, sym ? "ABC" : "123", 3 };
    for (int i = 0; i < 7; i++) {
        snprintf(lbl[19 + i], sizeof(lbl[19 + i]), "%c", r3[i]);
        keys[n++] = (frost_kbd_key_t){ 70 + i * 32, 194, 28, 34, lbl[19 + i], 1 };
    }
    keys[n++] = (frost_kbd_key_t){ 294, 194, 36, 34, "DEL", 2 };

    keys[n++] = (frost_kbd_key_t){ 62,  236, 32, 34, "/",     1 };
    keys[n++] = (frost_kbd_key_t){ 98,  236, 32, 34, "-",     1 };
    keys[n++] = (frost_kbd_key_t){ 134, 236, 70, 34, "SPACE", 1 };
    keys[n++] = (frost_kbd_key_t){ 208, 236, 32, 34, ".",     1 };
    keys[n++] = (frost_kbd_key_t){ 244, 236, 54, 34, "GO",    4 };
    return n;
}

void frost_screen_keyboard(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_store, pal->is_light);

    const char *prompt = ui->kbd_prompt[0] ? ui->kbd_prompt : "Search or repo";
    gfx_draw_text_c(px, GFX_F14, 180, 34, prompt, pal->mute);

    /* Input pill */
    gfx_fill_rrect(px, 52.f, 46.f, 256.f, 40.f, 20.f, pal->panel, 1.0f);
    if (ui->kbd_text[0])
        gfx_draw_text_trunc(px, GFX_F14, 180, 72, 232, 1, ui->kbd_text, pal->text);
    else
        gfx_draw_text_c(px, GFX_F14, 180, 72, "owner/repo", pal->mute);

    frost_kbd_key_t keys[36];
    int n = frost_kbd_layout(ui->kbd_sym, keys);
    for (int i = 0; i < n; i++) {
        int hi = (ui->kbd_hi == i);
        uint32_t bg = pal->panel2, tc = pal->text;
        if (keys[i].kind == 4) {
            bg = pal->snow;
            tc = pal->text_inv;
        } else if (hi) {
            bg = pal->snow;
            tc = pal->text_inv;
        }
        gfx_fill_rrect(px, (float)keys[i].x, (float)keys[i].y,
                       (float)keys[i].w, (float)keys[i].h, 8.f, bg, 1.0f);
        gfx_draw_text_c(px, GFX_F14, keys[i].x + keys[i].w / 2,
                        keys[i].y + 24, keys[i].label, tc);
    }
}

/* ---------- Screen: Search ---------- */

void frost_screen_search(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_store, pal->is_light);

    char hdr[64];
    if (ui->search_busy)
        snprintf(hdr, sizeof(hdr), "Searching GitHub...");
    else if (ui->search_err[0])
        snprintf(hdr, sizeof(hdr), "%s", ui->search_err);
    else
        snprintf(hdr, sizeof(hdr), "%d results on GitHub", ui->search_count);
    gfx_draw_text_trunc(px, GFX_F14, 180, 42, 320, 1, hdr, pal->mute);

    for (int k = 0; k < 2; k++) {
        int idx = ui->search_scroll + k;
        if (idx < 0 || idx >= ui->search_count) break;
        const sd_search_item_t *it = &ui->search_items[idx];
        int sel = (idx == ui->search_sel);
        float y = 74.f + k * 84.f;
        gfx_fill_rrect(px, 30.f, y, 300.f, 72.f, 22.f, sel ? pal->panel2 : pal->panel, 1.0f);
        gfx_draw_text_trunc(px, GFX_F17, 180, (int)y + 31, 276, 1, it->name, pal->text);
        gfx_draw_text_trunc(px, GFX_F12, 180, (int)y + 53, 276, 1, it->full_name, pal->mute);
    }

    gfx_fill_rrect(px, 106.f, 264.f, 148.f, 38.f, 19.f, pal->panel2, 1.0f);
    gfx_draw_text_c(px, GFX_F14, 180, 289, "Edit search", pal->text);
}

/* ---------- Screen: Confirm ---------- */

void frost_screen_confirm(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    int danger = (ui->confirm_mode == SD_CONFIRM_REMOVE ||
                  ui->confirm_mode == SD_CONFIRM_DELETE_FILE ||
                  ui->confirm_mode == SD_CONFIRM_EXIT);

    gfx_bg_blit(px, pal->bg, danger ? pal->tint_error
               : (ui->confirm_mode == SD_CONFIRM_DOWNLOAD ||
                  ui->confirm_mode == SD_CONFIRM_REINSTALL ||
                  ui->confirm_mode == SD_CONFIRM_UPDATE)
                 ? pal->tint_store : pal->tint_default, pal->is_light);

    gfx_icon_t icon = danger ? GFX_ICON_WARN
                   : (ui->confirm_mode == SD_CONFIRM_DOWNLOAD ||
                      ui->confirm_mode == SD_CONFIRM_REINSTALL)
                     ? GFX_ICON_DROP : GFX_ICON_BOX;
    gfx_draw_icon(px, icon, 180.f, 78.f, 2.0f, danger ? pal->red : pal->snow);

    gfx_draw_text_trunc(px, GFX_F22, 180, 136, 320, 1,
                        ui->confirm_title[0] ? ui->confirm_title : "Confirm", pal->text);
    gfx_draw_text_trunc(px, GFX_F14, 180, 162, 320, 1, ui->confirm_sub, pal->mute);

    /* Verified/Unaudited badge for download-like modes */
    if (ui->confirm_mode == SD_CONFIRM_DOWNLOAD ||
        ui->confirm_mode == SD_CONFIRM_REINSTALL ||
        ui->confirm_mode == SD_CONFIRM_UPDATE) {
        int ver = ui->confirm_verified;
        gfx_fill_rrect(px, 116.f, 180.f, 128.f, 28.f, 14.f,
                       ver ? pal->ok_bg : pal->warn_bg, 1.0f);
        gfx_draw_text_c(px, GFX_F12, 180, 199,
                        ver ? "Verified" : "Unaudited", ver ? pal->ok : pal->warn);
    }

    /* Bottom split buttons */
    uint32_t left_col = danger ? pal->red_bg : pal->snow;
    uint32_t left_txt = danger ? pal->text : pal->text_inv;
    gfx_fill_split_btn(px, 1, 236.f, 178.f, left_col, 1.0f);
    gfx_fill_split_btn(px, 0, 236.f, 178.f, pal->panel2, 1.0f);

    const char *primary;
    switch (ui->confirm_mode) {
    case SD_CONFIRM_DOWNLOAD:    primary = "Download"; break;
    case SD_CONFIRM_REINSTALL:   primary = "Reinstall"; break;
    case SD_CONFIRM_UPDATE:      primary = "Update"; break;
    case SD_CONFIRM_REMOVE:      primary = "Remove"; break;
    case SD_CONFIRM_DELETE_FILE: primary = "Delete"; break;
    default:                     primary = "Exit"; break;
    }
    gfx_draw_text_c(px, GFX_F17, 96, 272, primary, left_txt);
    gfx_draw_text_c(px, GFX_F17, 264, 272, "Cancel", pal->text);

    /* Selection highlight */
    if (ui->confirm_sel == 0)
        gfx_stroke_rrect(px, 4.f, 238.f, 172.f, 44.f, 20.f, 1.5f, left_txt, 0.5f);
    else
        gfx_stroke_rrect(px, 184.f, 238.f, 172.f, 44.f, 20.f, 1.5f, pal->text, 0.5f);
}

/* ---------- Screen: Done ---------- */

void frost_screen_done(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_done, pal->is_light);

    gfx_stroke_arc(px, 180.f, 180.f, 168.f, 0.f, 359.9f, 10.f, pal->ok, 1.f);
    gfx_draw_icon(px, GFX_ICON_CHECK, 180.f, 104.f, 2.8f, pal->ok);

    const char *title, *h1, *h2;
    switch (ui->done_kind) {
    case SD_DONE_NEW_APP:
        title = "App added";
        if (os_is_diskos()) {
            h1 = "Added to diskOS Apps menu";
            h2 = "Launch from diskOS Apps";
        } else {
            h1 = "First time only: open File Browser";
            h2 = "and tap app.json";
        }
        break;
    case SD_DONE_UPDATED:
        title = "App updated";
        h1 = "New version installed";
        h2 = "Ready to use";
        break;
    case SD_DONE_SELF_UPDATED:
        title = "SnowDrop updated";
        h1 = "Self-update complete";
        h2 = "Restart to run the new version";
        break;
    case SD_DONE_UP_TO_DATE:
        title = "Up to date";
        h1 = "Already on the latest version";
        h2 = "Nothing to do";
        break;
    default: /* SD_DONE_REMOVED */
        title = "App removed";
        h1 = "Removed from this Disc";
        h2 = "Delete icon cleared from menu";
        break;
    }

    gfx_draw_text_trunc(px, GFX_F22, 180, 176, 320, 1, title, pal->text);
    gfx_draw_text_trunc(px, GFX_F12, 180, 208, 320, 1, h1, pal->mute);
    gfx_draw_text_trunc(px, GFX_F12, 180, 228, 320, 1, h2, pal->mute);

    gfx_fill_rrect(px, 120.f, 260.f, 120.f, 40.f, 20.f, pal->snow, 1.0f);
    gfx_draw_text_c(px, GFX_F17, 180, 286, "Done", pal->text_inv);
}

/* ---------- Screen: Error ---------- */

void frost_screen_error(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_error, pal->is_light);

    gfx_stroke_arc(px, 180.f, 180.f, 168.f, 0.f, 359.9f, 10.f, pal->red, 1.f);
    gfx_draw_icon(px, GFX_ICON_WARN, 180.f, 100.f, 2.6f, pal->red);

    gfx_draw_text_c(px, GFX_F22, 180, 170,
                    ui->err_is_safety ? "Safety blocked" : "Action failed", pal->text);

    const char *msg = ui->srv.last_event[0] ? ui->srv.last_event : "Unknown error";
    gfx_draw_text_trunc(px, GFX_F12, 180, 204, 320, 1, msg, pal->mute);

    gfx_fill_rrect(px, 120.f, 260.f, 120.f, 40.f, 20.f, pal->panel2, 1.0f);
    gfx_draw_text_c(px, GFX_F17, 180, 286, "Back", pal->text);
}