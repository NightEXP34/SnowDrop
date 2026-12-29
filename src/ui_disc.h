/* SPDX-License-Identifier: MIT */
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
    SD_VIEW_FILES,
    SD_VIEW_FILE_ACT,
    SD_VIEW_SETTINGS,
    SD_VIEW_KEYBOARD,
    SD_VIEW_SEARCH,
    SD_VIEW_CONFIRM,
    SD_VIEW_TRANSFER,
    SD_VIEW_DONE,
    SD_VIEW_ERROR,
    SD_VIEW_OFFLINE
} sd_ui_view_t;

#define SD_STORE_MAX  16
#define SD_SEARCH_MAX 8
#define SD_FILES_MAX  64

typedef struct {
    char name[48];
    uint64_t size;
    uint8_t is_dir;
    uint8_t locked;
    uint8_t selected;
} sd_file_item_t;

typedef struct {
    char name[32];
    char author[24];
    char version[16];
    char repo[96];
    char url[256];
    uint8_t icon_kind;   /* 0=terminal/SSH, 1=transfer, 2=gamepad, 3=box */
    uint8_t verified;
    uint8_t on_disc;
} sd_store_item_t;

typedef struct {
    char full_name[96];  /* owner/repo */
    char name[36];       /* repo short name */
    char owner[28];      /* owner */
    int stars;
} sd_search_item_t;

typedef enum {
    SD_CONFIRM_DOWNLOAD = 0,  /* New app from STORE */
    SD_CONFIRM_REINSTALL,     /* Already on SD -> REINSTALL / CANCEL */
    SD_CONFIRM_UPDATE,        /* Update from MY APPS / SETUP */
    SD_CONFIRM_REMOVE,        /* Delete from MY APPS */
    SD_CONFIRM_DELETE_FILE,   /* Delete file/folder from FILES */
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
    int menu_sel;        /* 0=DROP, 1=STORE, 2=APPS, 3=FILES, 4=SETUP dot */
    int store_sel;       /* 0..store_count (last = + ADD APPS) */
    int store_scroll;    /* first visible tile index (multiple of 2) */
    int store_count;     /* number of catalog apps (excluding + ADD APPS) */
    sd_store_item_t store_items[SD_STORE_MAX];
    int store_on_disc[2];/* legacy alias kept synced for slots 0..1 */
    int settings_sel;    /* 0=Theme, 1=Self-Update */
    int app_idx;         /* active app index in APPS manager */
    char files_dir[160]; /* current relative dir in FILES ("" = SD root) */
    int files_count;
    int files_sel;
    int files_scroll;
    sd_file_item_t files_items[SD_FILES_MAX];
    int files_moving;          /* 1 while picking destination folder */
    int files_select_mode;     /* 1 while multi-selecting files/folders */
    int files_sel_count;       /* count of checked items in current dir */
    int files_delete_multi;    /* 1 when SD_CONFIRM_DELETE_FILE deletes checked items */
    char files_move_src[220];  /* relative path of item being moved */
    char files_move_name[48];
    char files_act_name[48];   /* active item in SD_VIEW_FILE_ACT */
    uint64_t files_act_size;
    uint8_t files_act_is_dir;
    uint8_t files_act_locked;
    char files_toast[48];
    int transfer_stage;  /* 0=RX, 1=UNZIP, 2=VERIFY */
    int kbd_sym;         /* 0=QWERTY letters, 1=123 symbols */
    int kbd_hi;          /* highlighted key index (-1 = none) */
    char kbd_prompt[32]; /* e.g. "ADD APPS" */
    char kbd_text[64];   /* current input text */
    char kbd_hint[48];   /* optional inline validation/tip message */
    int search_busy;     /* 1 while GitHub search request is running */
    int search_count;    /* 0..SD_SEARCH_MAX */
    int search_sel;      /* selected result index */
    int search_scroll;   /* top visible result row */
    char search_query[64];
    char search_err[96];
    sd_search_item_t search_items[SD_SEARCH_MAX];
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
    int offline_target;         /* 0=DROP, 1=STORE for SD_VIEW_OFFLINE retry */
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
