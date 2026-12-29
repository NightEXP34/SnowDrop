/* SPDX-License-Identifier: MIT */
#ifndef HTTP_SERVER_H
#define HTTP_SERVER_H

#include <stdint.h>

#define SNOWDROP_VERSION "0.1.2"

typedef enum {
    SD_THEME_GLACIER = 0,
    SD_THEME_JOY = 1
} sd_theme_t;

typedef enum {
    SD_UI_CLASSIC = 0,
    SD_UI_FROST = 1
} sd_ui_style_t;

typedef enum {
    SD_MODE_READY = 0,
    SD_MODE_UPLOADING,
    SD_MODE_DOWNLOADING,
    SD_MODE_EXTRACTING,
    SD_MODE_DONE,
    SD_MODE_ERROR
} sd_mode_t;

typedef struct {
    sd_mode_t mode;
    int port;
    char ip[64];
    char sd_root[256];
    uint64_t sd_free;
    uint64_t sd_total;
    int battery_pct;
    int is_charging;
    char active_name[96];
    uint64_t bytes_done;
    uint64_t bytes_total;
    uint64_t speed_bps;
    int apps_count;
    char last_event[96];
    uint32_t ui_gen;
    sd_theme_t theme;
    sd_ui_style_t ui_style;
    int exp_register;
    char update_repo[96];
    char version[16];
    char pin[8];
} sd_srv_status_t;

typedef struct sd_srv sd_srv_t;

/* registry_path NULL means the default /usr/data/fiio/third_party_apps.json. */
sd_srv_t *sd_srv_create(const char *sd_root, int port, const char *registry_path);
int sd_srv_start(sd_srv_t *srv);
int sd_srv_port(const sd_srv_t *srv);
/* Blocks serving requests until sd_srv_stop() is called. Returns 0 on clean stop. */
int sd_srv_run(sd_srv_t *srv);
void sd_srv_stop(sd_srv_t *srv);
void sd_srv_set_theme(sd_srv_t *srv, sd_theme_t theme);
void sd_srv_set_ui_style(sd_srv_t *srv, sd_ui_style_t style);
void sd_srv_set_exp_register(sd_srv_t *srv, int enabled);
void sd_srv_set_ip(sd_srv_t *srv, const char *ip);
void sd_srv_set_battery(sd_srv_t *srv, int pct, int is_charging);
/* Sets the session PIN. NULL or empty leaves the auto-generated PIN in place. */
void sd_srv_set_pin(sd_srv_t *srv, const char *pin);
void sd_srv_destroy(sd_srv_t *srv);

/* Thread-safe snapshot of the current status. */
void sd_srv_get_status(const sd_srv_t *srv, sd_srv_status_t *out);
/* Cheap monotonic counter for UI polling; bumps on every state change. */
uint32_t sd_srv_ui_gen(const sd_srv_t *srv);

#endif /* HTTP_SERVER_H */