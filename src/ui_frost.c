/* SPDX-License-Identifier: MIT */
/* Snowdrop Frost UI: faithful port of snowdrop-ui-mockup.html for the
 * circular 360x360 disc display. Supports both UI_FROST_DARK (Glacier)
 * and UI_FROST_LIGHT (Joy) palettes. */
#include "ui_frost.h"
#include "ui_gfx.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static int has_wifi(const sd_ui_state_t *ui)
{
    return ui->srv.ip[0] != '\0' && strcmp(ui->srv.ip, "0.0.0.0") != 0;
}

void ui_frost_fmt_bytes(uint64_t b, char *out, size_t cap)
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

void ui_frost_fmt_speed(uint64_t bps, char *out, size_t cap)
{
    if (bps >= 1024ULL * 1024ULL)
        snprintf(out, cap, "%.1f MB/s", (double)bps / (1024.0 * 1024.0));
    else if (bps >= 1024ULL)
        snprintf(out, cap, "%.0f KB/s", (double)bps / 1024.0);
    else
        snprintf(out, cap, "%llu B/s", (unsigned long long)bps);
}

/* ---------- Screen 1: annular quadrant menu ---------- */

static void frost_menu(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    gfx_bg_blit(px, pal->bg, pal->tint_default, pal->is_light);

    int online = has_wifi(ui);

    static const float a0[4] = { 180.f, 270.f, 90.f, 0.f };
    static const gfx_icon_t icons[4] = {
        GFX_ICON_DROP, GFX_ICON_STORE, GFX_ICON_APPS, GFX_ICON_FOLDER
    };
    for (int idx = 0; idx < 4; idx++) {
        float a = a0[idx];
        uint32_t accent;
        const char *title, *sub;
        char sub_buf[24];
        switch (idx) {
        case 0: accent = pal->tint_drop;  title = "Drop";    sub = online ? "Web + PIN" : "No Wi-Fi"; break;
        case 1: accent = pal->tint_store; title = "Store";   sub = online ? "Get apps"   : "No Wi-Fi"; break;
        case 2:
            accent = pal->tint_apps; title = "My Apps";
            snprintf(sub_buf, sizeof(sub_buf), "%d installed", ui->app_total);
            sub = sub_buf;
            break;
        default: accent = pal->tint_files; title = "Files"; sub = "microSD"; break;
        }

        int sel = (ui->menu_sel == idx);
        int dim = (!online && (idx == 0 || idx == 1));

        /* Sector fill */
        gfx_fill_sector(px, 180.f, 180.f, 64.f, 176.f, a + 2.f, a + 88.f,
                        sel ? pal->sector_hi : pal->sector, dim ? 0.32f : (sel ? 1.0f : 0.85f));
        /* Accent arc */
        gfx_stroke_arc(px, 180.f, 180.f, 171.f, a + 10.f, a + 80.f,
                       sel ? 7.5f : 6.0f, accent, dim ? 0.28f : 1.0f);

        /* Label center at r=118, deg = a + 45 */
        float rad = (a + 45.f) * (float)M_PI / 180.f;
        float x = 180.f + 118.f * cosf(rad);
        float y = 180.f + 118.f * sinf(rad);

        uint32_t icon_col = dim ? pal->mute : accent;
        uint32_t title_col = dim ? pal->mute : pal->text;
        uint32_t sub_col = dim ? pal->warn : (sel ? accent : pal->mute);

        gfx_fill_circle(px, x, y - 17.f, 23.f, accent, 0.18f);
        gfx_draw_icon(px, icons[idx], x, y - 17.f, 1.15f, icon_col);
        gfx_draw_text_c(px, GFX_F17, (int)x, (int)(y + 24.f), title, title_col);
        gfx_draw_text_c(px, GFX_F12, (int)x, (int)(y + 40.f), sub, sub_col);
    }

    /* Center Hub (r=60) */
    gfx_fill_circle(px, 180.f, 180.f, 60.f, pal->hub_bg, 0.90f);

    uint64_t sd_total = ui->srv.sd_total;
    uint64_t sd_free = ui->srv.sd_free;
    float used_frac = sd_total > 0 ? (float)((double)(sd_total - sd_free) / (double)sd_total) : 0.0f;
    if (used_frac < 0.f) used_frac = 0.f;
    if (used_frac > 1.f) used_frac = 1.f;

    int hub_sel = (ui->menu_sel == 4);
    if (hub_sel)
        gfx_stroke_circle(px, 180.f, 180.f, 61.f, 1.5f, pal->tint_drop, 0.5f);
    gfx_stroke_arc(px, 180.f, 180.f, 54.f, 0.f, 359.9f, 6.0f, pal->panel2, 1.0f);
    if (used_frac > 0.001f)
        gfx_stroke_arc(px, 180.f, 180.f, 54.f, -90.f, -90.f + 360.f * used_frac,
                       6.0f, hub_sel ? pal->tint_drop : pal->snow, 1.0f);

    gfx_draw_flake(px, 180, 158, 3.6f, pal->snow);

    double gb = (double)sd_free / (1024.0 * 1024.0 * 1024.0);
    char gbuf[16];
    snprintf(gbuf, sizeof(gbuf), "%.1f", gb);
    gfx_draw_text_c(px, GFX_F17, 180, 200, gbuf, pal->text);
    gfx_draw_text_c(px, GFX_F12, 180, 215, "GB free", pal->mute);

    /* Wi-Fi + Battery status pill at top-center seam */
    gfx_fill_rrect(px, 122.f, 10.f, 116.f, 24.f, 12.f, pal->hub_bg, 0.90f);
    gfx_stroke_rrect(px, 122.f, 10.f, 116.f, 24.f, 12.f, 1.f, pal->panel2, 1.0f);
    gfx_draw_wifi_status(px, 140, 22, online, pal->ok, pal->red);
    int bat = ui->srv.battery_pct;
    if (bat < 0) bat = 0;
    if (bat > 100) bat = 100;
    gfx_draw_battery_status(px, 160, 17, bat, ui->srv.is_charging,
                            pal->text, pal->ok, pal->warn, pal->red);
    char bbuf[8];
    snprintf(bbuf, sizeof(bbuf), "%d%%", bat);
    gfx_draw_text(px, GFX_F12, 190, 26, bbuf, pal->text);
}

/* ---------- Screen 2: offline ---------- */

static void frost_offline(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    (void)ui;
    gfx_bg_blit(px, pal->bg, pal->tint_error, pal->is_light);

    gfx_draw_wifi_status(px, 180, 86, 0, pal->ok, pal->red);

    gfx_draw_text_c(px, GFX_F22, 180, 138, "No Wi-Fi", pal->text);
    gfx_draw_text_c(px, GFX_F14, 180, 168, "Connect Wi-Fi in Disc Settings", pal->mute);
    gfx_draw_text_c(px, GFX_F12, 180, 190, "Needed for Drop and Store", pal->mute);

    /* Bottom split buttons */
    gfx_fill_split_btn(px, 1, 236.f, 178.f, pal->snow, 1.0f);
    gfx_fill_split_btn(px, 0, 236.f, 178.f, pal->panel2, 1.0f);
    gfx_draw_text_c(px, GFX_F17, 96, 272, "Retry", pal->text_inv);
    gfx_draw_text_c(px, GFX_F17, 264, 272, "Back", pal->text);
}

/* ---------- Screen 3: transfer ---------- */

static void fmt_eta(uint64_t secs, char *out, size_t cap)
{
    if (secs >= 60)
        snprintf(out, cap, "%llum %02llus",
                 (unsigned long long)(secs / 60),
                 (unsigned long long)(secs % 60));
    else
        snprintf(out, cap, "%llus", (unsigned long long)secs);
}

static void frost_transfer(uint32_t *px, const sd_ui_state_t *ui, const ui_frost_pal_t *pal)
{
    int send = (ui->srv.mode == SD_MODE_DOWNLOADING);
    gfx_bg_blit(px, pal->bg, pal->tint_default, pal->is_light);

    const char *fname = ui->srv.active_name[0] ? ui->srv.active_name : "applet.zip";
    gfx_draw_text_trunc(px, GFX_F14, 180, 44, 240, 1, fname, pal->text);

    int pct;
    if (ui->srv.bytes_total > 0)
        pct = (int)((ui->srv.bytes_done * 100ULL) / ui->srv.bytes_total);
    else
        pct = (ui->transfer_stage >= 1) ? 100 : 0;
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;

    gfx_draw_droplet(px, 180.f, 142.f, 1.35f, pct, pal);

    char pbuf[16];
    snprintf(pbuf, sizeof(pbuf), "%d%%", pct);
    gfx_draw_text_c(px, GFX_F32, 180, 168, pbuf, 0xFFFFFFFFu);

    char d_s[24], t_s[24], line1[64];
    ui_frost_fmt_bytes(ui->srv.bytes_done, d_s, sizeof(d_s));
    ui_frost_fmt_bytes(ui->srv.bytes_total, t_s, sizeof(t_s));
    snprintf(line1, sizeof(line1), "%s  %s / %s", send ? "Sending" : "Receiving", d_s, t_s);
    gfx_draw_text_c(px, GFX_F14, 180, 234, line1, pal->text);

    char line2[64];
    if (ui->srv.speed_bps > 0) {
        char spd[24], eta[24];
        ui_frost_fmt_speed(ui->srv.speed_bps, spd, sizeof(spd));
        uint64_t remain = ui->srv.bytes_total > ui->srv.bytes_done
                              ? ui->srv.bytes_total - ui->srv.bytes_done : 0;
        uint64_t secs = (uint64_t)((double)remain / (double)ui->srv.speed_bps);
        fmt_eta(secs, eta, sizeof(eta));
        snprintf(line2, sizeof(line2), "%s  ·  %s left", spd, eta);
    } else {
        snprintf(line2, sizeof(line2), "%s",
                 send ? "Sending to device"
                      : (ui->transfer_stage >= 1 ? "Extracting ZIP" : "Connecting..."));
    }
    gfx_draw_text_c(px, GFX_F12, 180, 256, line2, pal->snow);

    static const char *tx_steps[3] = { "Read", "Send", "Done" };
    static const char *rx_steps[3] = { "Receive", "Unzip", "Verify" };
    const char **steps = send ? tx_steps : rx_steps;
    for (int k = 0; k < 3; k++) {
        int x = 75 + k * 72;
        uint32_t col = (k < ui->transfer_stage) ? pal->tint_done
                       : (k == ui->transfer_stage) ? pal->snow : pal->panel2;
        gfx_fill_rrect(px, (float)x, 274.f, 66.f, 6.f, 3.f, col, 1.0f);
        gfx_draw_text_c(px, GFX_F12, x + 33, 297, steps[k],
                        k <= ui->transfer_stage ? pal->text : pal->mute);
    }

    gfx_draw_text_c(px, GFX_F12, 180, 326, "Keep the Disc on", pal->mute);
}

/* ---------- Public entry ---------- */

int ui_frost_render(sd_ui_fb_t *fb, const sd_ui_state_t *ui)
{
    const ui_frost_pal_t *pal =
        (ui->srv.theme == SD_THEME_JOY) ? &UI_FROST_LIGHT : &UI_FROST_DARK;

    switch (ui->view) {
    case SD_VIEW_MENU:
        frost_menu(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_OFFLINE:
        frost_offline(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_TRANSFER:
        frost_transfer(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_STORE:
        frost_screen_carousel(fb->pixels, ui, pal, 0);
        return 1;
    case SD_VIEW_APPS:
        frost_screen_carousel(fb->pixels, ui, pal, 1);
        return 1;
    case SD_VIEW_FILES:
        frost_screen_files(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_FILE_ACT:
        frost_screen_fileact(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_SETTINGS:
        frost_screen_settings(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_DROP:
        frost_screen_drop(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_QR_FULL:
        frost_screen_qr(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_KEYBOARD:
        frost_screen_keyboard(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_SEARCH:
        frost_screen_search(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_CONFIRM:
        frost_screen_confirm(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_DONE:
        frost_screen_done(fb->pixels, ui, pal);
        return 1;
    case SD_VIEW_ERROR:
        frost_screen_error(fb->pixels, ui, pal);
        return 1;
    default:
        return 0;
    }
}