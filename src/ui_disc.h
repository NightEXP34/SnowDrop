/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef SNOWDROP_UI_DISC_H
#define SNOWDROP_UI_DISC_H

#include "http_server.h"
#include "disc_hw_stub.h"
#include <stdint.h>

typedef enum {
    SD_VIEW_MENU = 0,
    SD_VIEW_DROP,
    SD_VIEW_QR_FULL,
    SD_VIEW_STORE,
    SD_VIEW_APPS,
    SD_VIEW_SETTINGS,
    SD_VIEW_KEYBOARD,
    SD_VIEW_CONFIRM,
    SD_VIEW_TRANSFER,
    SD_VIEW_DONE,
    SD_VIEW_ERROR
} sd_ui_view_t;

typedef enum {
    SD_CONFIRM_DOWNLOAD = 0,  /* New app from STORE */
    SD_CONFIRM_REINSTALL,     /* Already on SD -> REINSTALL / CANCEL */
    SD_CONFIRM_UPDATE,        /* Update from MY APPS / SETUP */
    SD_CONFIRM_REMOVE,        /* Delete from MY APPS */
    SD_CONFIRM_EXIT           /* Exit from MENU */
} sd_confirm_mode_t;

typedef enum {
    SD_DONE_NEW_APP = 0,      /* First-time download -> File Browser -> app.json */
    SD_DONE_UPDATED,          /* In-place update -> ready to use */
    SD_DONE_SELF_UPDATED,     /* SnowDrop self-update -> restart */
    SD_DONE_UP_TO_DATE,       /* Already latest version */
    SD_DONE_REMOVED           /* App removed -> delete icon in Disc menu if shown */
} sd_done_kind_t;

typedef struct {
    sd_ui_view_t view;
    int menu_sel;        /* 0=DROP, 1=STORE, 2=APPS, 3=SETTINGS */
    int store_sel;       /* 0..2 */
    int store_on_disc[2];/* 1 if verified app already exists in /apps */
    int settings_sel;    /* 0=Theme, 1=Self-Update */
    int app_idx;         /* active app index in APPS manager */
    int transfer_stage;  /* 0=RX, 1=UNZIP, 2=VERIFY */
    int kbd_sym;         /* 0=QWERTY letters, 1=123 symbols */
    int kbd_hi;          /* highlighted key index (-1 = none) */
    char kbd_prompt[32]; /* e.g. "GITHUB REPO" */
    char kbd_text[64];   /* current input text */
    char confirm_title[48];
    char confirm_sub[48];
    int confirm_verified;       /* 1=verified, 0=unaudited */
    sd_confirm_mode_t confirm_mode;
    int confirm_sel;            /* 0=primary action, 1=CANCEL */
    sd_done_kind_t done_kind;
    char done_folder[48];       /* folder slug for explicit File Browser hint */
    int err_is_safety;          /* 1=SAFETY BLOCKED, 0=ACTION FAILED */
    int is_pressed;             /* 1 while finger is touching down */
    int press_x;
    int press_y;
    char app_name[48];
    char app_folder[48];
    char app_meta[64];
    int app_is_self;            /* 1 if SnowDrop itself (REMOVE locked) */
    int app_can_update;         /* 1 if updateable from GitHub */
    int app_total;              /* real count of folders in /apps */
    sd_srv_status_t srv;
} sd_ui_state_t;

typedef struct {
    uint32_t pixels[DISC_SCREEN_W * DISC_SCREEN_H];
} sd_ui_fb_t;

void sd_ui_render_state(sd_ui_fb_t *fb, const sd_ui_state_t *ui, uint32_t tick_ms);
void sd_ui_render(sd_ui_fb_t *fb, const sd_srv_status_t *st, uint32_t tick_ms);
/* Touch hit-test for circular 360x360 QWERTY keyboard.
 * Returns: 1 (char written to *out_ch), 2 (backspace), 3 (toggle 123/ABC), 4 (GO/submit), 0 (miss). */
int sd_kbd_hit_test(int tx, int ty, int sym_mode, char *out_ch);

int sd_ui_save_ppm(const sd_ui_fb_t *fb, const char *path);
int sd_ui_blit_fbdev(const sd_ui_fb_t *fb, const char *fbdev_path);

#endif /* SNOWDROP_UI_DISC_H */
