/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "app_mgr.h"
#include "http_server.h"
#include "ui_disc.h"
#include "wifi_mgr.h"
#include "disc_hw_stub.h"
#include "zip_installer.h"

#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig) {
    (void)sig;
    g_stop = 1;
}

static void install_signal_handlers(void) {
    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
}

static uint64_t now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
}

static void *server_thread(void *arg) {
    sd_srv_t *srv = (sd_srv_t *)arg;
    sd_srv_run(srv);
    return NULL;
}

static int run_serve(const char *sd_root, int port, const char *registry_path, const char *pin) {
    sd_srv_t *srv = sd_srv_create(sd_root, port, registry_path);
    if (!srv) {
        fprintf(stderr, "snowdrop: out of memory\n");
        return 1;
    }
    sd_srv_set_pin(srv, pin);
    if (sd_srv_start(srv) != 0) {
        fprintf(stderr, "snowdrop: failed to bind port %d\n", port);
        sd_srv_destroy(srv);
        return 1;
    }

    pthread_t tid;
    if (pthread_create(&tid, NULL, server_thread, srv) != 0) {
        fprintf(stderr, "snowdrop: failed to create server thread\n");
        sd_srv_destroy(srv);
        return 1;
    }

    int actual_port = sd_srv_port(srv);
    printf("PORT=%d\n", actual_port);
    fflush(stdout);

    while (!g_stop) {
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 100000000 };
        nanosleep(&ts, NULL);
    }

    sd_srv_stop(srv);
    pthread_join(tid, NULL);
    sd_srv_destroy(srv);
    return 0;
}

static void populate_mock(sd_srv_status_t *st, const char *mode) {
    memset(st, 0, sizeof(*st));
    st->mode = SD_MODE_READY;
    st->port = 7273;
    snprintf(st->ip, sizeof(st->ip), "192.168.1.42");
    st->sd_free = 29800000000ULL;
    st->sd_total = 64000000000ULL;
    st->apps_count = 4;
    st->battery_pct = 86;
    st->is_charging = 0;
    snprintf(st->pin, sizeof(st->pin), "48291");

    if (strcmp(mode, "ready") == 0) {
        st->mode = SD_MODE_READY;
    } else if (strcmp(mode, "uploading") == 0) {
        st->mode = SD_MODE_UPLOADING;
        snprintf(st->active_name, sizeof(st->active_name), "snowsky-ssh-applet-v1.2.zip");
        st->bytes_done = 7340032;
        st->bytes_total = 10485760;
        st->speed_bps = 3565158;
        st->battery_pct = 84;
    } else if (strcmp(mode, "extracting") == 0) {
        st->mode = SD_MODE_EXTRACTING;
        snprintf(st->active_name, sizeof(st->active_name), "snowsky-ssh-applet-v1.2.zip");
        st->battery_pct = 83;
    } else if (strcmp(mode, "done") == 0) {
        st->mode = SD_MODE_DONE;
        snprintf(st->last_event, sizeof(st->last_event), "Installed: SSH Applet");
        st->battery_pct = 82;
    } else if (strcmp(mode, "error") == 0) {
        st->mode = SD_MODE_ERROR;
        snprintf(st->last_event, sizeof(st->last_event), "Zip-Slip rejected: ../../evil.txt");
        st->battery_pct = 80;
    }
}

static int run_screenshot(const char *mode, const char *out_path, sd_theme_t theme) {
    sd_ui_state_t ui;
    memset(&ui, 0, sizeof(ui));
    populate_mock(&ui.srv, mode);
    ui.srv.theme = theme;
    snprintf(ui.srv.version, sizeof(ui.srv.version), "%s", SNOWDROP_VERSION);
    snprintf(ui.srv.update_repo, sizeof(ui.srv.update_repo), "NightEXP34/SnowDrop");
    ui.menu_sel = 0;
    ui.store_sel = 0;
    ui.settings_sel = 0;
    ui.app_idx = 0;
    snprintf(ui.app_folder, sizeof(ui.app_folder), "disctransfer");
    snprintf(ui.app_meta, sizeof(ui.app_meta), "V0.2.2 - Verified");
    ui.app_total = 2;
    ui.app_can_update = 1;
    ui.store_on_disc[1] = 1;
    ui.done_kind = SD_DONE_NEW_APP;
    snprintf(ui.done_folder, sizeof(ui.done_folder), "disc-ssh");
    ui.err_is_safety = 1;

    if (strcmp(mode, "menu") == 0) {
        ui.view = SD_VIEW_MENU;
    } else if (strcmp(mode, "drop") == 0 || strcmp(mode, "ready") == 0) {
        ui.view = SD_VIEW_DROP;
    } else if (strcmp(mode, "qrfull") == 0) {
        ui.view = SD_VIEW_QR_FULL;
    } else if (strcmp(mode, "store") == 0) {
        ui.view = SD_VIEW_STORE;
    } else if (strcmp(mode, "apps") == 0) {
        ui.view = SD_VIEW_APPS;
    } else if (strcmp(mode, "settings") == 0) {
        ui.view = SD_VIEW_SETTINGS;
    } else if (strcmp(mode, "kbd") == 0) {
        ui.view = SD_VIEW_KEYBOARD;
        ui.kbd_sym = 0;
        ui.kbd_hi = 14; /* highlight 'G' */
        snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "INSTALL FROM GITHUB");
        snprintf(ui.kbd_text, sizeof(ui.kbd_text), "linuxct/disc-app");
    } else if (strcmp(mode, "transfer") == 0 || strcmp(mode, "uploading") == 0) {
        ui.view = SD_VIEW_TRANSFER;
        ui.transfer_stage = 0;
        snprintf(ui.srv.active_name, sizeof(ui.srv.active_name), "snowsky-ssh-applet-v1.2.zip");
        ui.srv.bytes_done = 7340032;
        ui.srv.bytes_total = 10485760;
        ui.srv.speed_bps = 3565158;
        ui.srv.battery_pct = 84;
    } else if (strcmp(mode, "extracting") == 0) {
        ui.view = SD_VIEW_TRANSFER;
        ui.transfer_stage = 1;
        snprintf(ui.srv.active_name, sizeof(ui.srv.active_name), "snowsky-ssh-applet-v1.2.zip");
        ui.srv.bytes_done = 10485760;
        ui.srv.bytes_total = 10485760;
        ui.srv.battery_pct = 83;
    } else if (strcmp(mode, "done") == 0) {
        ui.view = SD_VIEW_DONE;
    } else {
        ui.view = SD_VIEW_ERROR;
    }

    sd_ui_fb_t fb;
    sd_ui_render_state(&fb, &ui, 0);

    if (sd_ui_save_ppm(&fb, out_path) != 0) {
        fprintf(stderr, "snowdrop: failed to write %s\n", out_path);
        return 1;
    }
    return 0;
}
static int run_device(const char *sd_override, int port, const char *registry_path, const char *pin) {
    if (disc_hw_init() != 0) {
        fprintf(stderr, "snowdrop: disc_hw_init failed\n");
        return 1;
    }
    wifi_ensure_up();

    char sd_root[256];
    if (sd_detect_root(sd_override, sd_root, sizeof(sd_root)) != 0) {
        fprintf(stderr, "snowdrop: no SD card found\n");
        disc_hw_shutdown();
        return 1;
    }
    app_mgr_startup_cleanup(sd_root);

    sd_srv_t *srv = sd_srv_create(sd_root, port, registry_path);
    if (!srv) {
        fprintf(stderr, "snowdrop: out of memory\n");
        disc_hw_shutdown();
        return 1;
    }
    sd_srv_set_pin(srv, pin);
    if (sd_srv_start(srv) != 0) {
        fprintf(stderr, "snowdrop: failed to bind port %d\n", port);
        sd_srv_destroy(srv);
        disc_hw_shutdown();
        return 1;
    }

    pthread_t tid;
    if (pthread_create(&tid, NULL, server_thread, srv) != 0) {
        fprintf(stderr, "snowdrop: failed to create server thread\n");
        sd_srv_destroy(srv);
        disc_hw_shutdown();
        return 1;
    }

    sd_ui_state_t ui;
    memset(&ui, 0, sizeof(ui));
    ui.view = SD_VIEW_MENU;
    ui.kbd_hi = -1;
    snprintf(ui.srv.version, sizeof(ui.srv.version), "%s", SNOWDROP_VERSION);
    app_mgr_refresh_store(sd_root, &ui);
    app_mgr_refresh_apps(sd_root, &ui);

    char pending_url[256];
    char pending_repo[96];
    char pending_cur_tag[32];
    char pending_pinned_tag[32];
    char pending_source[24];
    int pending_is_update = 0;
    sd_ui_view_t confirm_return_view = SD_VIEW_STORE;
    pending_url[0] = '\0';
    pending_repo[0] = '\0';
    pending_cur_tag[0] = '\0';
    pending_pinned_tag[0] = '\0';
    pending_source[0] = '\0';

    sd_ui_fb_t fb;
    uint32_t last_gen = 0;
    uint64_t last_draw = 0;
    uint64_t last_activity = now_ms();
    uint64_t last_battery = 0;
    uint64_t last_ip_check = 0;
    char local_event[128] = "";
    int use_local_event = 0;
    int backlight_dimmed = 0;
    int first_draw = 1;
    int dirty = 1;
    int force_draw = 0;
    sd_mode_t last_srv_mode = SD_MODE_READY;

    while (!g_stop && !disc_hw_poll_exit()) {
        uint64_t now = now_ms();

        /* --- Input handling --- */
        disc_input_event_t evt;
        while (disc_hw_poll_input(&evt)) {
            /* Failsafe 5: transfer lock - drain & ignore all events
             * (except EXIT) while a download/extract job is running. */
            if (app_mgr_dl_is_active()) {
                if (evt.type == DISC_EVT_EXIT)
                    g_stop = 1;
                continue;
            }

            dirty = 1;
            last_activity = now;
            if (evt.type == DISC_EVT_PRESS) {
                ui.is_pressed = 1;
                ui.press_x = evt.x;
                ui.press_y = evt.y;
                dirty = 1;
                force_draw = 1;
                continue;
            }
            ui.is_pressed = 0;
            if (evt.type == DISC_EVT_TAP)
                force_draw = 1;
            if (evt.type == DISC_EVT_EXIT) {
                g_stop = 1;
                break;
            }
            if (ui.view == SD_VIEW_DONE || ui.view == SD_VIEW_ERROR) {
                if (evt.type == DISC_EVT_TAP || evt.type == DISC_EVT_SWIPE_LEFT ||
                    evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_UP ||
                    evt.type == DISC_EVT_SWIPE_DOWN || evt.type == DISC_EVT_KEY_SELECT ||
                    evt.type == DISC_EVT_KEY_BACK) {
                    use_local_event = 0;
                    ui.view = SD_VIEW_MENU;
                }
                continue;
            }
            switch (ui.view) {
            case SD_VIEW_MENU:
                if (evt.type == DISC_EVT_TAP) {
                    if (evt.x >= 62 && evt.x <= 174 && evt.y >= 76 && evt.y <= 162) {
                        ui.menu_sel = 0; ui.view = SD_VIEW_DROP;
                    } else if (evt.x >= 186 && evt.x <= 298 && evt.y >= 76 && evt.y <= 162) {
                        ui.menu_sel = 1; ui.view = SD_VIEW_STORE;
                        app_mgr_refresh_store(sd_root, &ui);
                    } else if (evt.x >= 62 && evt.x <= 174 && evt.y >= 174 && evt.y <= 260) {
                        ui.menu_sel = 2; ui.view = SD_VIEW_APPS;
                        app_mgr_refresh_apps(sd_root, &ui);
                    } else if (evt.x >= 186 && evt.x <= 298 && evt.y >= 174 && evt.y <= 260) {
                        ui.menu_sel = 3; ui.view = SD_VIEW_SETTINGS;
                    }
                } else if (evt.type == DISC_EVT_KEY_UP) {
                    ui.menu_sel = (ui.menu_sel + 3) % 4;
                } else if (evt.type == DISC_EVT_KEY_DOWN) {
                    ui.menu_sel = (ui.menu_sel + 1) % 4;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    switch (ui.menu_sel) {
                    case 0: ui.view = SD_VIEW_DROP; break;
                    case 1:
                        ui.view = SD_VIEW_STORE;
                        app_mgr_refresh_store(sd_root, &ui);
                        break;
                    case 2:
                        ui.view = SD_VIEW_APPS;
                        app_mgr_refresh_apps(sd_root, &ui);
                        break;
                    case 3: ui.view = SD_VIEW_SETTINGS; break;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK) {
                    ui.confirm_mode = SD_CONFIRM_EXIT;
                    ui.confirm_sel = 1;
                    confirm_return_view = SD_VIEW_MENU;
                    ui.view = SD_VIEW_CONFIRM;
                }
                break;
            case SD_VIEW_DROP: {
                int has_ip = (ui.srv.ip[0] != '\0' && strcmp(ui.srv.ip, "0.0.0.0") != 0);
                if (evt.type == DISC_EVT_TAP &&
                    evt.x >= 114 && evt.x <= 246 && evt.y >= 62 && evt.y <= 194) {
                    if (has_ip) {
                        ui.view = SD_VIEW_QR_FULL;
                    } else {
                        wifi_ensure_up();
                    }
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    if (has_ip) {
                        ui.view = SD_VIEW_QR_FULL;
                    } else {
                        wifi_ensure_up();
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_DOWN ||
                           evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_MENU;
                }
                break;
            }
            case SD_VIEW_QR_FULL:
                if (evt.type == DISC_EVT_TAP || evt.type == DISC_EVT_KEY_BACK ||
                    evt.type == DISC_EVT_KEY_SELECT || evt.type == DISC_EVT_SWIPE_LEFT ||
                    evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_UP ||
                    evt.type == DISC_EVT_SWIPE_DOWN) {
                    ui.view = SD_VIEW_DROP;
                }
                break;
            case SD_VIEW_STORE:
                if (evt.type == DISC_EVT_TAP) {
                    if (evt.x >= 56 && evt.x <= 304 && evt.y >= 76 && evt.y <= 134) {
                        /* Row 0: SSH Applet */
                        ui.store_sel = 0;
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "SSH Applet");
                        snprintf(pending_url, sizeof(pending_url),
                                 "https://github.com/linuxct/snowsky-disc-ssh-applet/releases/download/v0.2.0/disc-ssh.zip");
                        snprintf(pending_repo, sizeof(pending_repo), "linuxct/snowsky-disc-ssh-applet");
                        snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "v0.2.0");
                        snprintf(pending_source, sizeof(pending_source), "verified");
                        pending_is_update = 0;
                        confirm_return_view = SD_VIEW_STORE;
                        if (ui.store_on_disc[0]) {
                            ui.confirm_mode = SD_CONFIRM_REINSTALL;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "Already on SD (v0.2.0)");
                        } else {
                            ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                            ui.confirm_sel = 0;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "v0.2.0 - linuxct");
                        }
                        ui.confirm_verified = 1;
                        ui.view = SD_VIEW_CONFIRM;
                    } else if (evt.x >= 44 && evt.x <= 316 && evt.y >= 144 && evt.y <= 202) {
                        /* Row 1: DiscTransfer */
                        ui.store_sel = 1;
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "DiscTransfer");
                        snprintf(pending_url, sizeof(pending_url),
                                 "https://github.com/JackLiu56/DiscTransfer/releases/download/V0.2.2/DiscTransfer-V0.2.2-TF.zip");
                        snprintf(pending_repo, sizeof(pending_repo), "JackLiu56/DiscTransfer");
                        snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "V0.2.2");
                        snprintf(pending_source, sizeof(pending_source), "verified");
                        pending_is_update = 0;
                        confirm_return_view = SD_VIEW_STORE;
                        if (ui.store_on_disc[1]) {
                            ui.confirm_mode = SD_CONFIRM_REINSTALL;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "Already on SD (V0.2.2)");
                        } else {
                            ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                            ui.confirm_sel = 0;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "V0.2.2 - JackLiu56");
                        }
                        ui.confirm_verified = 1;
                        ui.view = SD_VIEW_CONFIRM;
                    } else if (evt.x >= 56 && evt.x <= 304 && evt.y >= 212 && evt.y <= 270) {
                        /* Row 2: + Custom Repo */
                        ui.store_sel = 2; ui.view = SD_VIEW_KEYBOARD;
                        ui.kbd_sym = 0; ui.kbd_hi = -1;
                        snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "GITHUB REPO");
                        ui.kbd_text[0] = '\0';
                    }
                } else if (evt.type == DISC_EVT_KEY_UP) {
                    ui.store_sel = (ui.store_sel + 2) % 3;
                } else if (evt.type == DISC_EVT_KEY_DOWN) {
                    ui.store_sel = (ui.store_sel + 1) % 3;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    if (ui.store_sel == 0) {
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "SSH Applet");
                        snprintf(pending_url, sizeof(pending_url),
                                 "https://github.com/linuxct/snowsky-disc-ssh-applet/releases/download/v0.2.0/disc-ssh.zip");
                        snprintf(pending_repo, sizeof(pending_repo), "linuxct/snowsky-disc-ssh-applet");
                        snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "v0.2.0");
                        snprintf(pending_source, sizeof(pending_source), "verified");
                        pending_is_update = 0;
                        confirm_return_view = SD_VIEW_STORE;
                        if (ui.store_on_disc[0]) {
                            ui.confirm_mode = SD_CONFIRM_REINSTALL;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "Already on SD (v0.2.0)");
                        } else {
                            ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                            ui.confirm_sel = 0;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "v0.2.0 - linuxct");
                        }
                        ui.confirm_verified = 1;
                        ui.view = SD_VIEW_CONFIRM;
                    } else if (ui.store_sel == 1) {
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "DiscTransfer");
                        snprintf(pending_url, sizeof(pending_url),
                                 "https://github.com/JackLiu56/DiscTransfer/releases/download/V0.2.2/DiscTransfer-V0.2.2-TF.zip");
                        snprintf(pending_repo, sizeof(pending_repo), "JackLiu56/DiscTransfer");
                        snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "V0.2.2");
                        snprintf(pending_source, sizeof(pending_source), "verified");
                        pending_is_update = 0;
                        confirm_return_view = SD_VIEW_STORE;
                        if (ui.store_on_disc[1]) {
                            ui.confirm_mode = SD_CONFIRM_REINSTALL;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "Already on SD (V0.2.2)");
                        } else {
                            ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                            ui.confirm_sel = 0;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "V0.2.2 - JackLiu56");
                        }
                        ui.confirm_verified = 1;
                        ui.view = SD_VIEW_CONFIRM;
                    } else {
                        ui.view = SD_VIEW_KEYBOARD;
                        ui.kbd_sym = 0; ui.kbd_hi = -1;
                        snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "GITHUB REPO");
                        ui.kbd_text[0] = '\0';
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_DOWN ||
                           evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_MENU;
                }
                break;
            case SD_VIEW_APPS:
                if (evt.type == DISC_EVT_SWIPE_LEFT || evt.type == DISC_EVT_KEY_DOWN) {
                    if (ui.app_total > 0) {
                        ui.app_idx = (ui.app_idx + 1) % ui.app_total;
                        app_mgr_refresh_apps(sd_root, &ui);
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT) {
                    if (ui.app_idx == 0) {
                        ui.view = SD_VIEW_MENU;
                    } else {
                        ui.app_idx--;
                        app_mgr_refresh_apps(sd_root, &ui);
                    }
                } else if (evt.type == DISC_EVT_KEY_UP) {
                    if (ui.app_idx > 0) ui.app_idx--;
                    app_mgr_refresh_apps(sd_root, &ui);
                } else if (evt.type == DISC_EVT_TAP && ui.app_total > 0) {
                    if (evt.x >= 56 && evt.x <= 174 && evt.y >= 202 && evt.y <= 240) {
                        /* UPDATE */
                        if (!ui.app_can_update) {
                            snprintf(local_event, sizeof(local_event),
                                     "Local app - update via Web DROP");
                            use_local_event = 1;
                            ui.err_is_safety = 0;
                            ui.view = SD_VIEW_ERROR;
                        } else {
                            char app_dir[320];
                            snprintf(app_dir, sizeof(app_dir), "%s/apps/%s", sd_root, ui.app_folder);
                            zip_app_meta_t meta;
                            memset(&meta, 0, sizeof(meta));
                            zip_read_meta(app_dir, &meta);
                            char repo[96];
                            char src[24];
                            if (meta.repo[0]) {
                                snprintf(repo, sizeof(repo), "%s", meta.repo);
                                snprintf(src, sizeof(src), "%s", meta.source);
                            } else {
                                app_mgr_resolve_repo(ui.app_folder, repo, sizeof(repo),
                                                     src, sizeof(src));
                            }
                            snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", ui.app_name);
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "%s", repo);
                            ui.confirm_mode = SD_CONFIRM_UPDATE;
                            ui.confirm_sel = 0;
                            ui.confirm_verified =
                                (strcmp(src, "verified") == 0 || strcmp(src, "self") == 0);
                            pending_url[0] = '\0';
                            snprintf(pending_repo, sizeof(pending_repo), "%s", repo);
                            snprintf(pending_cur_tag, sizeof(pending_cur_tag), "%s",
                                     ui.app_is_self ? SNOWDROP_VERSION : meta.tag);
                            snprintf(pending_source, sizeof(pending_source), "%s", src);
                            pending_is_update = 1;
                            confirm_return_view = SD_VIEW_APPS;
                            ui.view = SD_VIEW_CONFIRM;
                        }
                    } else if (evt.x >= 186 && evt.x <= 304 && evt.y >= 202 && evt.y <= 240) {
                        /* REMOVE */
                        if (!ui.app_is_self) {
                            ui.confirm_mode = SD_CONFIRM_REMOVE;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_title, sizeof(ui.confirm_title), "REMOVE %s?", ui.app_name);
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "apps/%s", ui.app_folder);
                            confirm_return_view = SD_VIEW_APPS;
                            ui.view = SD_VIEW_CONFIRM;
                        }
                    }
                } else if (evt.type == DISC_EVT_SWIPE_DOWN || evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_MENU;
                }
                break;
            case SD_VIEW_SETTINGS: {
                sd_theme_t cur = ui.srv.theme;
                sd_theme_t next = (cur == SD_THEME_GLACIER) ? SD_THEME_JOY : SD_THEME_GLACIER;
                if (evt.type == DISC_EVT_TAP) {
                    if (evt.x >= 46 && evt.x <= 314 && evt.y >= 92 && evt.y <= 156) {
                        sd_srv_set_theme(srv, next);
                    } else if (evt.x >= 46 && evt.x <= 314 && evt.y >= 168 && evt.y <= 232) {
                        ui.confirm_mode = SD_CONFIRM_UPDATE;
                        ui.confirm_verified = 1;
                        ui.confirm_sel = 0;
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "SnowDrop");
                        snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "NightEXP34/SnowDrop");
                        pending_url[0] = '\0';
                        snprintf(pending_repo, sizeof(pending_repo), "NightEXP34/SnowDrop");
                        snprintf(pending_cur_tag, sizeof(pending_cur_tag), "%s", SNOWDROP_VERSION);
                        snprintf(pending_source, sizeof(pending_source), "self");
                        pending_is_update = 1;
                        confirm_return_view = SD_VIEW_SETTINGS;
                        ui.view = SD_VIEW_CONFIRM;
                    }
                } else if (evt.type == DISC_EVT_KEY_UP) {
                    ui.settings_sel = (ui.settings_sel + 1) % 2;
                } else if (evt.type == DISC_EVT_KEY_DOWN) {
                    ui.settings_sel = (ui.settings_sel + 1) % 2;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    if (ui.settings_sel == 0) {
                        sd_srv_set_theme(srv, next);
                    } else {
                        ui.confirm_mode = SD_CONFIRM_UPDATE;
                        ui.confirm_verified = 1;
                        ui.confirm_sel = 0;
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "SnowDrop");
                        snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "NightEXP34/SnowDrop");
                        pending_url[0] = '\0';
                        snprintf(pending_repo, sizeof(pending_repo), "NightEXP34/SnowDrop");
                        snprintf(pending_cur_tag, sizeof(pending_cur_tag), "%s", SNOWDROP_VERSION);
                        snprintf(pending_source, sizeof(pending_source), "self");
                        pending_is_update = 1;
                        confirm_return_view = SD_VIEW_SETTINGS;
                        ui.view = SD_VIEW_CONFIRM;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_DOWN ||
                           evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_MENU;
                }
                break;
            }
            case SD_VIEW_KEYBOARD: {
                if (evt.type == DISC_EVT_TAP) {
                    char ch = 0;
                    int kind = sd_kbd_hit_test(evt.x, evt.y, ui.kbd_sym, &ch);
                    if (kind == 1) {
                        size_t len = strlen(ui.kbd_text);
                        if (len + 1 < sizeof(ui.kbd_text)) {
                            ui.kbd_text[len] = ch;
                            ui.kbd_text[len + 1] = '\0';
                        }
                    } else if (kind == 2) {
                        size_t len = strlen(ui.kbd_text);
                        if (len > 0) ui.kbd_text[len - 1] = '\0';
                    } else if (kind == 3) {
                        ui.kbd_sym = !ui.kbd_sym;
                    } else if (kind == 4) {
                        /* GO: validate repo path and go to confirm. */
                        if (ui.kbd_text[0] != '\0' && strchr(ui.kbd_text, '/') != NULL) {
                            int valid = 1;
                            for (size_t i = 0; ui.kbd_text[i]; i++) {
                                char c = ui.kbd_text[i];
                                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                      (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                                      c == '/' || c == '-')) {
                                    valid = 0;
                                    break;
                                }
                            }
                            if (valid) {
                                snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", ui.kbd_text);
                                snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "Latest GitHub Release");
                                ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                                ui.confirm_verified = 0;
                                ui.confirm_sel = 0;
                                pending_url[0] = '\0';
                                snprintf(pending_repo, sizeof(pending_repo), "%s", ui.kbd_text);
                                pending_pinned_tag[0] = '\0';
                                snprintf(pending_source, sizeof(pending_source), "github");
                                pending_is_update = 0;
                                confirm_return_view = SD_VIEW_STORE;
                                ui.view = SD_VIEW_CONFIRM;
                            }
                        }
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_DOWN ||
                           evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_STORE;
                }
                break;
            }
            case SD_VIEW_CONFIRM:
                if (evt.type == DISC_EVT_TAP) {
                    if (evt.x >= 50 && evt.x <= 174 && evt.y >= 206 && evt.y <= 250) {
                        /* Primary action */
                        if (ui.confirm_mode == SD_CONFIRM_EXIT) {
                            g_stop = 1;
                            break;
                        }
                        if (ui.confirm_mode == SD_CONFIRM_REMOVE) {
                            app_mgr_remove_app(sd_root, ui.app_folder);
                            snprintf(local_event, sizeof(local_event), "Removed: %s", ui.app_name);
                            use_local_event = 1;
                            ui.done_kind = SD_DONE_REMOVED;
                            app_mgr_refresh_store(sd_root, &ui);
                            ui.app_idx = 0;
                            app_mgr_refresh_apps(sd_root, &ui);
                            ui.view = SD_VIEW_DONE;
                            break;
                        }
                        /* DOWNLOAD / REINSTALL / UPDATE */
                        char pre_err[128];
                        if (!app_mgr_preflight_ok(sd_root, pre_err, sizeof(pre_err))) {
                            snprintf(local_event, sizeof(local_event), "%s", pre_err);
                            use_local_event = 1;
                            ui.err_is_safety = 0;
                            ui.view = SD_VIEW_ERROR;
                            break;
                        }
                        app_mgr_job_t job;
                        memset(&job, 0, sizeof(job));
                        job.sd_root = sd_root;
                        job.registry_path = registry_path;
                        job.title = ui.confirm_title;
                        job.url = pending_url;
                        job.repo = pending_repo;
                        job.cur_tag = pending_cur_tag;
                        job.pinned_tag = pending_pinned_tag;
                        job.source = pending_source;
                        job.is_update = pending_is_update;
                        app_mgr_dl_start(&job);
                        ui.view = SD_VIEW_TRANSFER;
                        ui.transfer_stage = 0;
                    } else if (evt.x >= 186 && evt.x <= 310 && evt.y >= 206 && evt.y <= 250) {
                        /* Cancel */
                        ui.view = confirm_return_view;
                    }
                } else if (evt.type == DISC_EVT_KEY_UP || evt.type == DISC_EVT_KEY_DOWN) {
                    ui.confirm_sel = 1 - ui.confirm_sel;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    if (ui.confirm_sel == 0) {
                        if (ui.confirm_mode == SD_CONFIRM_EXIT) {
                            g_stop = 1;
                            break;
                        }
                        if (ui.confirm_mode == SD_CONFIRM_REMOVE) {
                            app_mgr_remove_app(sd_root, ui.app_folder);
                            snprintf(local_event, sizeof(local_event), "Removed: %s", ui.app_name);
                            use_local_event = 1;
                            ui.done_kind = SD_DONE_REMOVED;
                            app_mgr_refresh_store(sd_root, &ui);
                            ui.app_idx = 0;
                            app_mgr_refresh_apps(sd_root, &ui);
                            ui.view = SD_VIEW_DONE;
                            break;
                        }
                        char pre_err[128];
                        if (!app_mgr_preflight_ok(sd_root, pre_err, sizeof(pre_err))) {
                            snprintf(local_event, sizeof(local_event), "%s", pre_err);
                            use_local_event = 1;
                            ui.err_is_safety = 0;
                            ui.view = SD_VIEW_ERROR;
                            break;
                        }
                        app_mgr_job_t job;
                        memset(&job, 0, sizeof(job));
                        job.sd_root = sd_root;
                        job.registry_path = registry_path;
                        job.title = ui.confirm_title;
                        job.url = pending_url;
                        job.repo = pending_repo;
                        job.cur_tag = pending_cur_tag;
                        job.pinned_tag = pending_pinned_tag;
                        job.source = pending_source;
                        job.is_update = pending_is_update;
                        app_mgr_dl_start(&job);
                        ui.view = SD_VIEW_TRANSFER;
                        ui.transfer_stage = 0;
                    } else {
                        ui.view = confirm_return_view;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = confirm_return_view;
                }
                break;
            default:
                break;
            }
        }

        /* --- Sync server status --- */
        sd_srv_get_status(srv, &ui.srv);

        /* --- Download job progress --- */
        app_mgr_progress_t prog;
        if (app_mgr_dl_poll(&prog)) {
            if (!prog.finished) {
                ui.view = SD_VIEW_TRANSFER;
                ui.transfer_stage = prog.stage;
                ui.srv.bytes_done = prog.bytes_done;
                ui.srv.bytes_total = prog.bytes_total;
                ui.srv.speed_bps = prog.speed_bps;
                snprintf(ui.srv.active_name, sizeof(ui.srv.active_name), "%s", prog.title);
                dirty = 1;
            } else {
                snprintf(local_event, sizeof(local_event), "%s", prog.msg);
                use_local_event = 1;
                ui.done_kind = prog.done_kind;
                snprintf(ui.done_folder, sizeof(ui.done_folder), "%s", prog.done_folder);
                ui.err_is_safety = prog.is_safety;
                app_mgr_refresh_store(sd_root, &ui);
                app_mgr_refresh_apps(sd_root, &ui);
                ui.view = prog.ok ? SD_VIEW_DONE : SD_VIEW_ERROR;
                dirty = 1;
                force_draw = 1;
            }
        }

        if (use_local_event) {
            snprintf(ui.srv.last_event, sizeof(ui.srv.last_event), "%s", local_event);
        }
        if (use_local_event && ui.view == SD_VIEW_MENU)
            use_local_event = 0;
        if (ui.srv.mode == SD_MODE_UPLOADING)
            use_local_event = 0;

        if (now - last_battery >= 5000) {
            int pct = disc_hw_battery_pct();
            if (pct >= 0) ui.srv.battery_pct = pct;
            ui.srv.is_charging = disc_hw_is_charging();
            last_battery = now;
        }
        if (now - last_ip_check >= 2000) {
            if (ui.srv.ip[0] == '\0' || strcmp(ui.srv.ip, "0.0.0.0") == 0)
                wifi_get_ip(ui.srv.ip, sizeof(ui.srv.ip));
            last_ip_check = now;
        }
        if (ui.srv.mode != last_srv_mode) {
            switch (ui.srv.mode) {
            case SD_MODE_UPLOADING:
                ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 0; break;
            case SD_MODE_EXTRACTING:
                ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 1; break;
            case SD_MODE_DONE:
                ui.view = SD_VIEW_DONE; break;
            case SD_MODE_ERROR:
                ui.view = SD_VIEW_ERROR; break;
            default:
                break;
            }
            last_srv_mode = ui.srv.mode;
            dirty = 1;
        }

        /* --- Render --- */
        uint32_t gen = sd_srv_ui_gen(srv);
        int throttle_ok = (now - last_draw >= 100);
        int battery_refresh = (now - last_battery >= 5000);
        if (first_draw || dirty || force_draw || (gen != last_gen && throttle_ok) || battery_refresh) {
            sd_ui_render_state(&fb, &ui, (uint32_t)now);
            disc_hw_blit(fb.pixels);
            last_gen = gen;
            last_draw = now;
            first_draw = 0;
            dirty = 0;
            force_draw = 0;
            if (backlight_dimmed) {
                disc_hw_set_brightness(80);
                backlight_dimmed = 0;
            }
        }

        if (!backlight_dimmed && now - last_activity > 30000) {
            disc_hw_set_brightness(25);
            backlight_dimmed = 1;
        }

        struct timespec ts = { .tv_sec = 0, .tv_nsec = 20000000 };
        nanosleep(&ts, NULL);
    }

    sd_srv_stop(srv);
    pthread_join(tid, NULL);
    sd_srv_destroy(srv);
    disc_hw_shutdown();
    return 0;
}

int main(int argc, char **argv) {
    install_signal_handlers();

    const char *sd_path = NULL;
    const char *registry_path = NULL;
    const char *screenshot_mode = NULL;
    const char *screenshot_out = NULL;
    sd_theme_t theme = SD_THEME_GLACIER;
    int port = 7273;
    int serve_mode = 0;
    const char *pin = NULL;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--serve") == 0 && i + 1 < argc) {
            serve_mode = 1;
            sd_path = argv[++i];
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                port = atoi(argv[++i]);
            }
            if (i + 1 < argc && argv[i + 1][0] != '-') {
                registry_path = argv[++i];
            }
        } else if (strcmp(argv[i], "--port") == 0 && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (strcmp(argv[i], "--sd") == 0 && i + 1 < argc) {
            sd_path = argv[++i];
        } else if (strcmp(argv[i], "--registry") == 0 && i + 1 < argc) {
            registry_path = argv[++i];
        } else if (strcmp(argv[i], "--theme") == 0 && i + 1 < argc) {
            const char *t = argv[++i];
            theme = (strcmp(t, "joy") == 0) ? SD_THEME_JOY : SD_THEME_GLACIER;
        } else if (strcmp(argv[i], "--pin") == 0 && i + 1 < argc) {
            pin = argv[++i];
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 2 < argc) {
            screenshot_mode = argv[++i];
            screenshot_out = argv[++i];
        }
    }

    if (screenshot_mode && screenshot_out) {
        return run_screenshot(screenshot_mode, screenshot_out, theme);
    }

    if (serve_mode) {
        if (!sd_path) {
            fprintf(stderr, "snowdrop: --serve requires <sd_root>\n");
            return 1;
        }
        return run_serve(sd_path, port, registry_path, pin);
    }

    return run_device(sd_path, port, registry_path, pin);
}