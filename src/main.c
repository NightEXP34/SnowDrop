/* SPDX-License-Identifier: MIT */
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
    if (os_is_diskos())
        diskos_sync_existing_apps(sd_root);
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

static int run_screenshot(const char *mode, const char *out_path, sd_theme_t theme,
                          sd_ui_style_t ui_style, int force_offline) {
    sd_ui_state_t ui;
    memset(&ui, 0, sizeof(ui));
    populate_mock(&ui.srv, mode);
    ui.srv.theme = theme;
    ui.srv.ui_style = ui_style;
    ui.srv.sd_free = (uint64_t)(27.8 * 1024 * 1024 * 1024);
    ui.srv.sd_total = 64ULL * 1024 * 1024 * 1024;
    ui.app_total = 4;
    ui.srv.battery_pct = 86;
    if (force_offline || strcmp(mode, "menu-offline") == 0 || strcmp(mode, "offline") == 0) {
        ui.srv.ip[0] = '\0';
    } else {
        snprintf(ui.srv.ip, sizeof(ui.srv.ip), "192.168.1.42");
    }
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
    app_mgr_refresh_store("/nonexistent", &ui);
    ui.store_items[1].on_disc = 1;
    ui.store_on_disc[1] = 1;
    ui.done_kind = SD_DONE_NEW_APP;
    snprintf(ui.done_folder, sizeof(ui.done_folder), "disc-ssh");
    ui.err_is_safety = 1;

    if (strcmp(mode, "menu") == 0) {
        ui.view = SD_VIEW_MENU;
    } else if (strcmp(mode, "menu-offline") == 0) {
        ui.view = SD_VIEW_MENU;
    } else if (strcmp(mode, "offline") == 0) {
        ui.view = SD_VIEW_OFFLINE;
    } else if (strcmp(mode, "files") == 0 || strcmp(mode, "files-move") == 0 ||
               strcmp(mode, "file-act") == 0 || strcmp(mode, "files-select") == 0) {
        ui.files_count = 3;
        snprintf(ui.files_items[0].name, sizeof(ui.files_items[0].name), "ROMs");
        ui.files_items[0].is_dir = 1;
        snprintf(ui.files_items[1].name, sizeof(ui.files_items[1].name), "music");
        ui.files_items[1].is_dir = 1;
        snprintf(ui.files_items[2].name, sizeof(ui.files_items[2].name), "Pokemon FireRed.gba");
        ui.files_items[2].size = 16777216ULL;
        if (strcmp(mode, "files-move") == 0) {
            ui.view = SD_VIEW_FILES;
            ui.files_moving = 1;
            snprintf(ui.files_move_name, sizeof(ui.files_move_name), "Pokemon FireRed.gba");
            snprintf(ui.files_move_src, sizeof(ui.files_move_src), "Pokemon FireRed.gba");
        } else if (strcmp(mode, "file-act") == 0) {
            ui.view = SD_VIEW_FILE_ACT;
            snprintf(ui.files_act_name, sizeof(ui.files_act_name), "Pokemon FireRed.gba");
            ui.files_act_size = 16777216ULL;
        } else if (strcmp(mode, "files-select") == 0) {
            ui.view = SD_VIEW_FILES;
            ui.files_select_mode = 1;
            ui.files_items[0].selected = 1;
            ui.files_items[1].selected = 1;
            ui.files_items[2].locked = 1;
            ui.files_sel_count = 2;
        } else {
            ui.view = SD_VIEW_FILES;
        }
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
    } else if (strcmp(mode, "search") == 0) {
        ui.view = SD_VIEW_SEARCH;
        snprintf(ui.search_query, sizeof(ui.search_query), "snowboy");
        ui.search_count = 3;
        const char *fn[3] = {"NightEXP34/SnowBoy", "eudj1n/snowsky-disc-doom",
                             "linuxct/snowsky-disc-ssh-applet"};
        const int stars[3] = {12, 9, 14};
        for (int i = 0; i < 3; i++) {
            snprintf(ui.search_items[i].full_name, sizeof(ui.search_items[i].full_name), "%s", fn[i]);
            const char *slash = strchr(fn[i], '/');
            size_t olen = (size_t)(slash - fn[i]);
            memcpy(ui.search_items[i].owner, fn[i], olen);
            ui.search_items[i].owner[olen] = '\0';
            snprintf(ui.search_items[i].name, sizeof(ui.search_items[i].name), "%s", slash + 1);
            ui.search_items[i].stars = stars[i];
        }
    } else if (strcmp(mode, "search-busy") == 0) {
        ui.view = SD_VIEW_SEARCH;
        ui.search_busy = 1;
        snprintf(ui.search_query, sizeof(ui.search_query), "snowboy");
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
    } else if (strcmp(mode, "sending") == 0) {
        ui.view = SD_VIEW_TRANSFER;
        ui.srv.mode = SD_MODE_DOWNLOADING;
        snprintf(ui.srv.active_name, sizeof(ui.srv.active_name), "Pokemon FireRed.gba");
        ui.srv.bytes_done = 10485760;
        ui.srv.bytes_total = 16777216;
        ui.srv.speed_bps = 1887436;
        ui.transfer_stage = 1;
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
static int is_online(const char *ip) {
    return ip[0] != '\0' && strcmp(ip, "0.0.0.0") != 0;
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
    if (os_is_diskos())
        diskos_sync_existing_apps(sd_root);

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
    {
        int init_bat = disc_hw_battery_pct();
        if (init_bat < 0) init_bat = 0;
        sd_srv_set_battery(srv, init_bat, disc_hw_is_charging());
    }
    app_mgr_refresh_store(sd_root, &ui);
    app_mgr_refresh_apps(sd_root, &ui);

    char pending_url[256];
    char pending_repo[96];
    char pending_cur_tag[32];
    char pending_pinned_tag[32];
    char pending_source[24];
    int pending_is_update = 0;
    sd_ui_view_t confirm_return_view = SD_VIEW_STORE;
    enum { KBD_MODE_REPO = 0, KBD_MODE_MKDIR, KBD_MODE_RENAME } kbd_mode = KBD_MODE_REPO;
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
                    if (ui.srv.ui_style == SD_UI_FROST) {
                        int dx = evt.x - 180;
                        int dy = evt.y - 180;
                        int r2 = dx * dx + dy * dy;
                        if (r2 <= 62 * 62) {
                            ui.menu_sel = 4; ui.view = SD_VIEW_SETTINGS;
                        } else if (dx < 0 && dy < 0) {
                            ui.menu_sel = 0;
                            if (is_online(ui.srv.ip)) ui.view = SD_VIEW_DROP;
                            else { ui.offline_target = 0; ui.view = SD_VIEW_OFFLINE; }
                        } else if (dx >= 0 && dy < 0) {
                            ui.menu_sel = 1;
                            if (is_online(ui.srv.ip)) {
                                ui.view = SD_VIEW_STORE;
                                app_mgr_refresh_store(sd_root, &ui);
                            } else { ui.offline_target = 1; ui.view = SD_VIEW_OFFLINE; }
                        } else if (dx < 0 && dy >= 0) {
                            ui.menu_sel = 2; ui.view = SD_VIEW_APPS;
                            app_mgr_refresh_apps(sd_root, &ui);
                        } else {
                            ui.menu_sel = 3; ui.view = SD_VIEW_FILES;
                            ui.files_dir[0] = '\0';
                            ui.files_moving = 0;
                            ui.files_toast[0] = '\0';
                            ui.files_select_mode = 0;
                            ui.files_sel_count = 0;
                            ui.files_delete_multi = 0;
                            app_mgr_list_dir(sd_root, "", &ui);
                        }
                    } else if (evt.x >= 62 && evt.x <= 174 && evt.y >= 76 && evt.y <= 162) {
                        ui.menu_sel = 0;
                        if (is_online(ui.srv.ip)) ui.view = SD_VIEW_DROP;
                        else { ui.offline_target = 0; ui.view = SD_VIEW_OFFLINE; }
                    } else if (evt.x >= 186 && evt.x <= 298 && evt.y >= 76 && evt.y <= 162) {
                        ui.menu_sel = 1;
                        if (is_online(ui.srv.ip)) {
                            ui.view = SD_VIEW_STORE;
                            app_mgr_refresh_store(sd_root, &ui);
                        } else { ui.offline_target = 1; ui.view = SD_VIEW_OFFLINE; }
                    } else if (evt.x >= 62 && evt.x <= 174 && evt.y >= 174 && evt.y <= 260) {
                        ui.menu_sel = 2; ui.view = SD_VIEW_APPS;
                        app_mgr_refresh_apps(sd_root, &ui);
                    } else if (evt.x >= 186 && evt.x <= 298 && evt.y >= 174 && evt.y <= 260) {
                        ui.menu_sel = 3; ui.view = SD_VIEW_FILES;
                        ui.files_dir[0] = '\0';
                        ui.files_moving = 0;
                        ui.files_toast[0] = '\0';
                        ui.files_select_mode = 0;
                        ui.files_sel_count = 0;
                        ui.files_delete_multi = 0;
                        app_mgr_list_dir(sd_root, "", &ui);
                    } else if ((evt.x - 180) * (evt.x - 180) + (evt.y - 315) * (evt.y - 315) <= 24 * 24) {
                        ui.menu_sel = 4; ui.view = SD_VIEW_SETTINGS;
                    }
                } else if (evt.type == DISC_EVT_KEY_UP) {
                    ui.menu_sel = (ui.menu_sel + 4) % 5;
                } else if (evt.type == DISC_EVT_KEY_DOWN) {
                    ui.menu_sel = (ui.menu_sel + 1) % 5;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    switch (ui.menu_sel) {
                    case 0:
                        if (is_online(ui.srv.ip)) ui.view = SD_VIEW_DROP;
                        else { ui.offline_target = 0; ui.view = SD_VIEW_OFFLINE; }
                        break;
                    case 1:
                        if (is_online(ui.srv.ip)) {
                            ui.view = SD_VIEW_STORE;
                            app_mgr_refresh_store(sd_root, &ui);
                        } else { ui.offline_target = 1; ui.view = SD_VIEW_OFFLINE; }
                        break;
                    case 2:
                        ui.view = SD_VIEW_APPS;
                        app_mgr_refresh_apps(sd_root, &ui);
                        break;
                    case 3:
                        ui.view = SD_VIEW_FILES;
                        ui.files_dir[0] = '\0';
                        ui.files_moving = 0;
                        ui.files_toast[0] = '\0';
                        ui.files_select_mode = 0;
                        ui.files_sel_count = 0;
                        ui.files_delete_multi = 0;
                        app_mgr_list_dir(sd_root, "", &ui);
                        break;
                    case 4: ui.view = SD_VIEW_SETTINGS; break;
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
                if (evt.type == DISC_EVT_TAP && ui.srv.ui_style == SD_UI_FROST) {
                    if (evt.x >= 108 && evt.x <= 252 && evt.y >= 58 && evt.y <= 202) {
                        if (has_ip) {
                            ui.view = SD_VIEW_QR_FULL;
                        } else {
                            wifi_ensure_up();
                        }
                    } else if (evt.x >= 130 && evt.x <= 230 && evt.y >= 304 && evt.y <= 344) {
                        ui.view = SD_VIEW_MENU;
                    }
                } else if (evt.type == DISC_EVT_TAP &&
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
            case SD_VIEW_OFFLINE:
                if ((evt.type == DISC_EVT_TAP && evt.y >= 210 && evt.x < 180) ||
                    evt.type == DISC_EVT_KEY_SELECT) {
                    wifi_ensure_up();
                    char live_ip[64];
                    wifi_get_ip(live_ip, sizeof(live_ip));
                    sd_srv_set_ip(srv, live_ip);
                    snprintf(ui.srv.ip, sizeof(ui.srv.ip), "%s", live_ip);
                    if (is_online(ui.srv.ip)) {
                        if (ui.offline_target == 0) {
                            ui.view = SD_VIEW_DROP;
                        } else {
                            app_mgr_refresh_store(sd_root, &ui);
                            ui.view = SD_VIEW_STORE;
                        }
                    }
                } else if ((evt.type == DISC_EVT_TAP && evt.y >= 210 && evt.x >= 180) ||
                           evt.type == DISC_EVT_KEY_BACK || evt.type == DISC_EVT_SWIPE_RIGHT) {
                    ui.view = SD_VIEW_MENU;
                }
                break;
            case SD_VIEW_QR_FULL:
                if (evt.type == DISC_EVT_TAP || evt.type == DISC_EVT_KEY_BACK ||
                    evt.type == DISC_EVT_KEY_SELECT || evt.type == DISC_EVT_SWIPE_LEFT ||
                    evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_UP ||
                    evt.type == DISC_EVT_SWIPE_DOWN) {
                    ui.view = SD_VIEW_DROP;
                }
                break;
            case SD_VIEW_STORE: {
                int total_tiles = ui.store_count + 1;
                int max_scroll = total_tiles > 4 ? ((total_tiles - 1) / 2 - 1) * 2 : 0;
                if (evt.type == DISC_EVT_TAP && ui.srv.ui_style == SD_UI_FROST) {
                    if (evt.x >= 120 && evt.x <= 240 && evt.y >= 10 && evt.y <= 50) {
                        ui.view = SD_VIEW_MENU;
                    } else if (evt.x >= 20 && evt.x <= 84 && evt.y >= 88 && evt.y <= 152) {
                        if (ui.store_count > 0)
                            ui.store_sel = (ui.store_sel + ui.store_count - 1) % ui.store_count;
                    } else if (evt.x >= 276 && evt.x <= 340 && evt.y >= 88 && evt.y <= 152) {
                        if (ui.store_count > 0)
                            ui.store_sel = (ui.store_sel + 1) % ui.store_count;
                    } else if (evt.y >= 236 && evt.x < 180) {
                        if (ui.store_count > 0 && ui.store_sel < ui.store_count) {
                            const sd_store_item_t *it = &ui.store_items[ui.store_sel];
                            snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", it->name);
                            snprintf(pending_url, sizeof(pending_url), "%s", it->url);
                            snprintf(pending_repo, sizeof(pending_repo), "%s", it->repo);
                            snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "%s", it->version);
                            snprintf(pending_source, sizeof(pending_source), "verified");
                            pending_is_update = 0;
                            confirm_return_view = SD_VIEW_STORE;
                            if (it->on_disc) {
                                ui.confirm_mode = SD_CONFIRM_REINSTALL;
                                ui.confirm_sel = 1;
                                snprintf(ui.confirm_sub, sizeof(ui.confirm_sub),
                                         "Already on SD (%s)", it->version);
                            } else {
                                ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                                ui.confirm_sel = 0;
                                snprintf(ui.confirm_sub, sizeof(ui.confirm_sub),
                                         "%s - %s", it->version, it->author);
                            }
                            ui.confirm_verified = 1;
                            ui.view = SD_VIEW_CONFIRM;
                        }
                    } else if (evt.y >= 236 && evt.x >= 180) {
                        kbd_mode = KBD_MODE_REPO;
                        ui.view = SD_VIEW_KEYBOARD;
                        ui.kbd_sym = 0;
                        ui.kbd_hi = -1;
                        snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "ADD APPS");
                        ui.kbd_text[0] = '\0';
                        ui.kbd_hint[0] = '\0';
                    }
                } else if (evt.type == DISC_EVT_TAP) {
                    static const int tx[4] = {60, 186, 60, 186};
                    static const int ty[4] = {74, 74, 172, 172};
                    for (int slot = 0; slot < 4; slot++) {
                        if (evt.x >= tx[slot] && evt.x <= tx[slot] + 114 &&
                            evt.y >= ty[slot] && evt.y <= ty[slot] + 88) {
                            int idx = ui.store_scroll + slot;
                            if (idx < ui.store_count) {
                                const sd_store_item_t *it = &ui.store_items[idx];
                                ui.store_sel = idx;
                                snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", it->name);
                                snprintf(pending_url, sizeof(pending_url), "%s", it->url);
                                snprintf(pending_repo, sizeof(pending_repo), "%s", it->repo);
                                snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "%s", it->version);
                                snprintf(pending_source, sizeof(pending_source), "verified");
                                pending_is_update = 0;
                                confirm_return_view = SD_VIEW_STORE;
                                if (it->on_disc) {
                                    ui.confirm_mode = SD_CONFIRM_REINSTALL;
                                    ui.confirm_sel = 1;
                                    snprintf(ui.confirm_sub, sizeof(ui.confirm_sub),
                                             "Already on SD (%s)", it->version);
                                } else {
                                    ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                                    ui.confirm_sel = 0;
                                    snprintf(ui.confirm_sub, sizeof(ui.confirm_sub),
                                             "%s - %s", it->version, it->author);
                                }
                                ui.confirm_verified = 1;
                                ui.view = SD_VIEW_CONFIRM;
                            } else if (idx == ui.store_count) {
                                ui.store_sel = idx;
                                kbd_mode = KBD_MODE_REPO;
                                ui.view = SD_VIEW_KEYBOARD;
                                ui.kbd_sym = 0;
                                ui.kbd_hi = -1;
                                snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "ADD APPS");
                                ui.kbd_text[0] = '\0';
                                ui.kbd_hint[0] = '\0';
                            }
                            break;
                        }
                    }
                } else if (evt.type == DISC_EVT_KEY_UP) {
                    ui.store_sel = (ui.store_sel + total_tiles - 1) % total_tiles;
                    if (ui.store_sel < ui.store_scroll) ui.store_scroll = ui.store_sel;
                    else if (ui.store_sel >= ui.store_scroll + 2 && ui.store_scroll < max_scroll)
                        ui.store_scroll += 2;
                } else if (evt.type == DISC_EVT_KEY_DOWN) {
                    ui.store_sel = (ui.store_sel + 1) % total_tiles;
                    if (ui.store_sel >= ui.store_scroll + 2)
                        ui.store_scroll = ui.store_sel - (ui.store_sel % 2 == 0 ? 0 : 1);
                    else if (ui.store_sel < ui.store_scroll)
                        ui.store_scroll = ui.store_sel;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    if (ui.store_sel < ui.store_count) {
                        const sd_store_item_t *it = &ui.store_items[ui.store_sel];
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", it->name);
                        snprintf(pending_url, sizeof(pending_url), "%s", it->url);
                        snprintf(pending_repo, sizeof(pending_repo), "%s", it->repo);
                        snprintf(pending_pinned_tag, sizeof(pending_pinned_tag), "%s", it->version);
                        snprintf(pending_source, sizeof(pending_source), "verified");
                        pending_is_update = 0;
                        confirm_return_view = SD_VIEW_STORE;
                        if (it->on_disc) {
                            ui.confirm_mode = SD_CONFIRM_REINSTALL;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub),
                                     "Already on SD (%s)", it->version);
                        } else {
                            ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                            ui.confirm_sel = 0;
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub),
                                     "%s - %s", it->version, it->author);
                        }
                        ui.confirm_verified = 1;
                        ui.view = SD_VIEW_CONFIRM;
                    } else {
                        kbd_mode = KBD_MODE_REPO;
                        ui.view = SD_VIEW_KEYBOARD;
                        ui.kbd_sym = 0;
                        ui.kbd_hi = -1;
                        snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "ADD APPS");
                        ui.kbd_text[0] = '\0';
                        ui.kbd_hint[0] = '\0';
                    }
                } else if (evt.type == DISC_EVT_SWIPE_LEFT && ui.srv.ui_style == SD_UI_FROST) {
                    if (ui.store_count > 0)
                        ui.store_sel = (ui.store_sel + 1) % ui.store_count;
                } else if (evt.type == DISC_EVT_SWIPE_UP) {
                    if (ui.store_scroll < max_scroll) {
                        ui.store_scroll += 2;
                        if (ui.store_scroll > max_scroll) ui.store_scroll = max_scroll;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_DOWN) {
                    if (ui.store_scroll > 0) {
                        ui.store_scroll -= 2;
                        if (ui.store_scroll < 0) ui.store_scroll = 0;
                    } else {
                        ui.view = SD_VIEW_MENU;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_MENU;
                }
                break;
            }
            case SD_VIEW_APPS:
                if (evt.type == DISC_EVT_TAP && ui.srv.ui_style == SD_UI_FROST) {
                    if (evt.x >= 120 && evt.x <= 240 && evt.y >= 10 && evt.y <= 50) {
                        ui.view = SD_VIEW_MENU;
                    } else if (evt.x >= 20 && evt.x <= 84 && evt.y >= 88 && evt.y <= 152) {
                        if (ui.app_total > 0) {
                            ui.app_idx = (ui.app_idx + ui.app_total - 1) % ui.app_total;
                            app_mgr_refresh_apps(sd_root, &ui);
                        }
                    } else if (evt.x >= 276 && evt.x <= 340 && evt.y >= 88 && evt.y <= 152) {
                        if (ui.app_total > 0) {
                            ui.app_idx = (ui.app_idx + 1) % ui.app_total;
                            app_mgr_refresh_apps(sd_root, &ui);
                        }
                    } else if (evt.y >= 236 && evt.x < 180 && ui.app_total > 0) {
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
                    } else if (evt.y >= 236 && evt.x >= 180 && ui.app_total > 0) {
                        if (!ui.app_is_self) {
                            ui.confirm_mode = SD_CONFIRM_REMOVE;
                            ui.confirm_sel = 1;
                            snprintf(ui.confirm_title, sizeof(ui.confirm_title), "REMOVE %s?", ui.app_name);
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "apps/%s", ui.app_folder);
                            confirm_return_view = SD_VIEW_APPS;
                            ui.view = SD_VIEW_CONFIRM;
                        }
                    }
                } else if (evt.type == DISC_EVT_SWIPE_LEFT || evt.type == DISC_EVT_KEY_DOWN) {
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
                sd_ui_style_t cur_style = ui.srv.ui_style;
                sd_ui_style_t next_style =
                    (cur_style == SD_UI_CLASSIC) ? SD_UI_FROST : SD_UI_CLASSIC;
                if (evt.type == DISC_EVT_TAP) {
                    if (ui.srv.ui_style == SD_UI_FROST) {
                        if (evt.x >= 34 && evt.x <= 326 && evt.y >= 54 && evt.y <= 106) {
                            sd_srv_set_ui_style(srv, next_style);
                        } else if (evt.x >= 34 && evt.x <= 326 && evt.y >= 114 && evt.y <= 166) {
                            sd_srv_set_theme(srv, next);
                        } else if (evt.x >= 34 && evt.x <= 326 && evt.y >= 174 && evt.y <= 226) {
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
                        } else if (evt.x >= 132 && evt.x <= 228 && evt.y >= 276 && evt.y <= 314) {
                            ui.view = SD_VIEW_MENU;
                        }
                    } else if (evt.x >= 46 && evt.x <= 314 && evt.y >= 76 && evt.y <= 126) {
                        sd_srv_set_ui_style(srv, next_style);
                    } else if (evt.x >= 46 && evt.x <= 314 && evt.y >= 136 && evt.y <= 186) {
                        sd_srv_set_theme(srv, next);
                    } else if (evt.x >= 46 && evt.x <= 314 && evt.y >= 196 && evt.y <= 246) {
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
                    ui.settings_sel = (ui.settings_sel + 2) % 3;
                } else if (evt.type == DISC_EVT_KEY_DOWN) {
                    ui.settings_sel = (ui.settings_sel + 1) % 3;
                } else if (evt.type == DISC_EVT_KEY_SELECT) {
                    if (ui.settings_sel == 0) {
                        sd_srv_set_ui_style(srv, next_style);
                    } else if (ui.settings_sel == 1) {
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
                        ui.kbd_hint[0] = '\0';
                    } else if (kind == 2) {
                        size_t len = strlen(ui.kbd_text);
                        if (len > 0) ui.kbd_text[len - 1] = '\0';
                        ui.kbd_hint[0] = '\0';
                    } else if (kind == 3) {
                        ui.kbd_sym = !ui.kbd_sym;
                    } else if (kind == 4) {
                        /* GO: repo path -> confirm, keyword -> search. */
                        char trimmed[64];
                        const char *s = ui.kbd_text;
                        while (*s == ' ') s++;
                        size_t tl = strlen(s);
                        while (tl > 0 && s[tl - 1] == ' ') tl--;
                        if (tl >= sizeof(trimmed)) tl = sizeof(trimmed) - 1;
                        memcpy(trimmed, s, tl);
                        trimmed[tl] = '\0';

                        if (kbd_mode == KBD_MODE_MKDIR || kbd_mode == KBD_MODE_RENAME) {
                            int ok = trimmed[0] != '\0' && strchr(trimmed, '/') == NULL &&
                                     strstr(trimmed, "..") == NULL;
                            if (!ok) {
                                snprintf(ui.kbd_hint, sizeof(ui.kbd_hint),
                                         "INVALID FOLDER NAME");
                            } else if (kbd_mode == KBD_MODE_MKDIR) {
                                char err[128];
                                if (app_mgr_fs_mkdir(sd_root, ui.files_dir, trimmed, err,
                                                     sizeof(err)) == 0) {
                                    app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                    snprintf(ui.files_toast, sizeof(ui.files_toast),
                                             "FOLDER CREATED");
                                    ui.view = SD_VIEW_FILES;
                                } else {
                                    snprintf(ui.kbd_hint, sizeof(ui.kbd_hint), "%s",
                                             err[0] ? err : "INVALID FOLDER NAME");
                                }
                            } else {
                                char from_rel[220];
                                char to_rel[220];
                                char err[128];
                                if (ui.files_dir[0])
                                    snprintf(from_rel, sizeof(from_rel), "%s/%s",
                                             ui.files_dir, ui.files_act_name);
                                else
                                    snprintf(from_rel, sizeof(from_rel), "%s",
                                             ui.files_act_name);
                                if (ui.files_dir[0])
                                    snprintf(to_rel, sizeof(to_rel), "%s/%s",
                                             ui.files_dir, trimmed);
                                else
                                    snprintf(to_rel, sizeof(to_rel), "%s", trimmed);
                                if (app_mgr_fs_move(sd_root, from_rel, to_rel, err,
                                                    sizeof(err)) == 0) {
                                    app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                    snprintf(ui.files_toast, sizeof(ui.files_toast),
                                             "RENAMED");
                                    ui.view = SD_VIEW_FILES;
                                } else {
                                    snprintf(ui.kbd_hint, sizeof(ui.kbd_hint), "%s",
                                             err[0] ? err : "INVALID FOLDER NAME");
                                }
                            }
                        } else if (trimmed[0] == '\0') {
                            snprintf(ui.kbd_hint, sizeof(ui.kbd_hint),
                                     "TYPE OWNER/REPO OR KEYWORD");
                        } else if (strchr(trimmed, '/') != NULL) {
                            const char *slash = strchr(trimmed, '/');
                            int valid = (slash != trimmed && slash[1] != '\0');
                            for (size_t i = 0; valid && trimmed[i]; i++) {
                                char c = trimmed[i];
                                if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                                      (c >= '0' && c <= '9') || c == '.' || c == '_' ||
                                      c == '/' || c == '-')) {
                                    valid = 0;
                                }
                            }
                            if (!valid) {
                                snprintf(ui.kbd_hint, sizeof(ui.kbd_hint),
                                         "USE FORMAT OWNER/REPO");
                            } else {
                                snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", trimmed);
                                snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "Latest GitHub Release");
                                ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                                ui.confirm_verified = 0;
                                ui.confirm_sel = 0;
                                pending_url[0] = '\0';
                                snprintf(pending_repo, sizeof(pending_repo), "%s", trimmed);
                                pending_pinned_tag[0] = '\0';
                                snprintf(pending_source, sizeof(pending_source), "github");
                                pending_is_update = 0;
                                confirm_return_view = SD_VIEW_KEYBOARD;
                                ui.view = SD_VIEW_CONFIRM;
                            }
                        } else {
                            snprintf(ui.search_query, sizeof(ui.search_query), "%s", trimmed);
                            ui.search_busy = 1;
                            ui.search_count = 0;
                            ui.search_sel = 0;
                            ui.search_scroll = 0;
                            ui.search_err[0] = '\0';
                            app_mgr_search_start(trimmed);
                            ui.view = SD_VIEW_SEARCH;
                        }
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_SWIPE_DOWN ||
                           evt.type == DISC_EVT_KEY_BACK) {
                    if (kbd_mode == KBD_MODE_MKDIR)
                        ui.view = SD_VIEW_FILES;
                    else if (kbd_mode == KBD_MODE_RENAME)
                        ui.view = SD_VIEW_FILE_ACT;
                    else
                        ui.view = SD_VIEW_STORE;
                }
                break;
            }
            case SD_VIEW_FILES: {
                int is_frost = (ui.srv.ui_style == SD_UI_FROST);
                static const int ys_c[3] = {78, 138, 198};
                static const int xs_c[3] = {56, 44, 56};
                static const int ws_c[3] = {248, 272, 248};
                static const int ys_f[3] = {54, 118, 182};
                static const int xs_f[3] = {36, 22, 36};
                static const int ws_f[3] = {288, 316, 288};
                const int *ys = is_frost ? ys_f : ys_c;
                const int *xs = is_frost ? xs_f : xs_c;
                const int *ws = is_frost ? ws_f : ws_c;
                int row_h = is_frost ? 56 : 52;
                int pill_y0 = is_frost ? 264 : 260;
                int pill_y1 = is_frost ? 302 : 296;
                int do_back = 0;

                if (evt.type == DISC_EVT_TAP) {
                    if (is_frost && evt.x >= 132 && evt.x <= 228 &&
                        evt.y >= 310 && evt.y <= 344) {
                        do_back = 1;
                    } else if (evt.y >= pill_y0 && evt.y <= pill_y1) {
                        int left_hit = is_frost ? (evt.x >= 62 && evt.x <= 174)
                                                : (ui.files_select_mode == 1 ? (evt.x >= 66 && evt.x <= 196)
                                                   : (ui.files_moving ? (evt.x >= 72 && evt.x <= 196)
                                                                      : (evt.x >= 66 && evt.x <= 174)));
                        int right_hit = is_frost ? (evt.x >= 186 && evt.x <= 298)
                                                 : (ui.files_select_mode == 1 ? (evt.x >= 204 && evt.x <= 294)
                                                    : (ui.files_moving ? (evt.x >= 204 && evt.x <= 288)
                                                                       : (evt.x >= 182 && evt.x <= 294)));
                        if (ui.files_select_mode == 1) {
                            if (left_hit) {
                                if (ui.files_sel_count == 0) {
                                    for (int i = 0; i < ui.files_count; i++) {
                                        if (!ui.files_items[i].locked)
                                            ui.files_items[i].selected = 1;
                                    }
                                    ui.files_sel_count = 0;
                                    for (int i = 0; i < ui.files_count; i++)
                                        if (ui.files_items[i].selected && !ui.files_items[i].locked)
                                            ui.files_sel_count++;
                                } else {
                                    ui.confirm_mode = SD_CONFIRM_DELETE_FILE;
                                    ui.files_delete_multi = 1;
                                    ui.confirm_sel = 1;
                                    snprintf(ui.confirm_title, sizeof(ui.confirm_title),
                                             "DELETE %d ITEMS?", ui.files_sel_count);
                                    snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "/%s",
                                             ui.files_dir);
                                    confirm_return_view = SD_VIEW_FILES;
                                    ui.view = SD_VIEW_CONFIRM;
                                }
                            } else if (right_hit) {
                                ui.files_select_mode = 0;
                                for (int i = 0; i < ui.files_count; i++)
                                    ui.files_items[i].selected = 0;
                                ui.files_sel_count = 0;
                                ui.files_toast[0] = '\0';
                            }
                        } else if (ui.files_moving) {
                            if (left_hit) {
                                char to_rel[220];
                                char err[128];
                                if (ui.files_dir[0])
                                    snprintf(to_rel, sizeof(to_rel), "%s/%s",
                                             ui.files_dir, ui.files_move_name);
                                else
                                    snprintf(to_rel, sizeof(to_rel), "%s",
                                             ui.files_move_name);
                                app_mgr_fs_move(sd_root, ui.files_move_src, to_rel, err,
                                                sizeof(err));
                                ui.files_moving = 0;
                                snprintf(ui.files_toast, sizeof(ui.files_toast), "%s",
                                         err[0] ? err : "MOVED!");
                                app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                            } else if (right_hit) {
                                ui.files_moving = 0;
                                ui.files_toast[0] = '\0';
                            }
                        } else if (!ui.files_select_mode) {
                            if (left_hit) {
                                ui.files_select_mode = 1;
                                for (int i = 0; i < ui.files_count; i++)
                                    ui.files_items[i].selected = 0;
                                ui.files_sel_count = 0;
                                ui.files_toast[0] = '\0';
                            } else if (right_hit) {
                                kbd_mode = KBD_MODE_MKDIR;
                                ui.kbd_sym = 0;
                                ui.kbd_hi = -1;
                                snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "NEW FOLDER");
                                ui.kbd_text[0] = '\0';
                                ui.kbd_hint[0] = '\0';
                                ui.view = SD_VIEW_KEYBOARD;
                            }
                        }
                    } else {
                        for (int i = 0; i < 3; i++) {
                            if (evt.x >= xs[i] && evt.x <= xs[i] + ws[i] &&
                                evt.y >= ys[i] && evt.y <= ys[i] + row_h) {
                                int idx = ui.files_scroll + i;
                                if (idx < ui.files_count) {
                                    sd_file_item_t *it = &ui.files_items[idx];
                                    if (ui.files_select_mode == 1) {
                                        if (!it->locked) {
                                            it->selected = !it->selected;
                                            ui.files_sel_count = 0;
                                            for (int j = 0; j < ui.files_count; j++)
                                                if (ui.files_items[j].selected && !ui.files_items[j].locked)
                                                    ui.files_sel_count++;
                                        } else {
                                            snprintf(ui.files_toast, sizeof(ui.files_toast),
                                                     "PROTECTED");
                                        }
                                        break;
                                    }
                                    ui.files_sel = idx;
                                    ui.files_toast[0] = '\0';
                                    if (it->is_dir) {
                                        if (!ui.files_moving && evt.x >= xs[i] + ws[i] - 46) {
                                            snprintf(ui.files_act_name, sizeof(ui.files_act_name),
                                                     "%s", it->name);
                                            ui.files_act_size = it->size;
                                            ui.files_act_is_dir = it->is_dir;
                                            ui.files_act_locked = it->locked;
                                            ui.view = SD_VIEW_FILE_ACT;
                                        } else {
                                            if (ui.files_dir[0])
                                                snprintf(ui.files_dir, sizeof(ui.files_dir),
                                                         "%s/%s", ui.files_dir, it->name);
                                            else
                                                snprintf(ui.files_dir, sizeof(ui.files_dir),
                                                         "%s", it->name);
                                            ui.files_sel = 0;
                                            ui.files_scroll = 0;
                                            ui.files_select_mode = 0;
                                            ui.files_sel_count = 0;
                                            ui.files_delete_multi = 0;
                                            app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                        }
                                    } else if (!ui.files_moving) {
                                        snprintf(ui.files_act_name, sizeof(ui.files_act_name),
                                                 "%s", it->name);
                                        ui.files_act_size = it->size;
                                        ui.files_act_is_dir = it->is_dir;
                                        ui.files_act_locked = it->locked;
                                        ui.view = SD_VIEW_FILE_ACT;
                                    }
                                }
                                break;
                            }
                        }
                    }
                } else if (evt.type == DISC_EVT_KEY_SELECT && ui.files_sel >= 0 &&
                           ui.files_sel < ui.files_count) {
                    sd_file_item_t *it = &ui.files_items[ui.files_sel];
                    if (ui.files_select_mode == 1) {
                        if (!it->locked) {
                            it->selected = !it->selected;
                            ui.files_sel_count = 0;
                            for (int j = 0; j < ui.files_count; j++)
                                if (ui.files_items[j].selected && !ui.files_items[j].locked)
                                    ui.files_sel_count++;
                        } else {
                            snprintf(ui.files_toast, sizeof(ui.files_toast), "PROTECTED");
                        }
                    } else if (it->is_dir) {
                        if (ui.files_dir[0])
                            snprintf(ui.files_dir, sizeof(ui.files_dir),
                                     "%s/%s", ui.files_dir, it->name);
                        else
                            snprintf(ui.files_dir, sizeof(ui.files_dir), "%s", it->name);
                        ui.files_sel = 0;
                        ui.files_scroll = 0;
                        app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                    } else if (!ui.files_moving) {
                        snprintf(ui.files_act_name, sizeof(ui.files_act_name), "%s", it->name);
                        ui.files_act_size = it->size;
                        ui.files_act_is_dir = it->is_dir;
                        ui.files_act_locked = it->locked;
                        ui.view = SD_VIEW_FILE_ACT;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_UP || evt.type == DISC_EVT_KEY_DOWN) {
                    if (ui.files_sel < ui.files_count - 1) ui.files_sel++;
                    if (ui.files_sel >= ui.files_scroll + 3) ui.files_scroll++;
                } else if (evt.type == DISC_EVT_SWIPE_DOWN || evt.type == DISC_EVT_KEY_UP) {
                    if (ui.files_sel > 0) ui.files_sel--;
                    if (ui.files_sel < ui.files_scroll) ui.files_scroll = ui.files_sel;
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK) {
                    do_back = 1;
                }
                if (do_back) {
                    if (ui.files_select_mode == 1) {
                        for (int i = 0; i < ui.files_count; i++)
                            ui.files_items[i].selected = 0;
                        ui.files_select_mode = 0;
                        ui.files_sel_count = 0;
                    } else if (ui.files_dir[0]) {
                        char *slash = strrchr(ui.files_dir, '/');
                        if (slash) *slash = '\0';
                        else ui.files_dir[0] = '\0';
                        ui.files_select_mode = 0;
                        ui.files_sel_count = 0;
                        ui.files_delete_multi = 0;
                        app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                    } else {
                        ui.files_moving = 0;
                        ui.files_select_mode = 0;
                        ui.files_sel_count = 0;
                        ui.files_delete_multi = 0;
                        ui.view = SD_VIEW_MENU;
                    }
                }
                break;
            }
            case SD_VIEW_FILE_ACT:
                if (evt.type == DISC_EVT_TAP) {
                    int act = 0; /* 1=rename, 2=move, 3=delete, 4=back */
                    if (ui.srv.ui_style == SD_UI_FROST) {
                        int dx = evt.x - 180, dy = evt.y - 180;
                        if (dx * dx + dy * dy <= 56 * 56) act = 4;
                        else if (!ui.files_act_locked) {
                            if (dy < 0 && dx < 0) act = 1;
                            else if (dy < 0 && dx >= 0) act = 2;
                            else act = 3;
                        }
                    } else if (!ui.files_act_locked) {
                        if (evt.x >= 52 && evt.x <= 174 && evt.y >= 184 && evt.y <= 224) act = 1;
                        else if (evt.x >= 186 && evt.x <= 308 && evt.y >= 184 && evt.y <= 224) act = 2;
                        else if (evt.x >= 96 && evt.x <= 264 && evt.y >= 236 && evt.y <= 274) act = 3;
                    }
                    if (act == 4) {
                        ui.view = SD_VIEW_FILES;
                    } else if (act == 1) {
                        kbd_mode = KBD_MODE_RENAME;
                        ui.kbd_sym = 0;
                        ui.kbd_hi = -1;
                        snprintf(ui.kbd_prompt, sizeof(ui.kbd_prompt), "RENAME");
                        snprintf(ui.kbd_text, sizeof(ui.kbd_text), "%s", ui.files_act_name);
                        ui.kbd_hint[0] = '\0';
                        ui.view = SD_VIEW_KEYBOARD;
                    } else if (act == 2) {
                        if (ui.files_dir[0])
                            snprintf(ui.files_move_src, sizeof(ui.files_move_src), "%s/%s",
                                     ui.files_dir, ui.files_act_name);
                        else
                            snprintf(ui.files_move_src, sizeof(ui.files_move_src), "%s",
                                     ui.files_act_name);
                        snprintf(ui.files_move_name, sizeof(ui.files_move_name), "%s",
                                 ui.files_act_name);
                        ui.files_moving = 1;
                        ui.files_toast[0] = '\0';
                        ui.view = SD_VIEW_FILES;
                    } else if (act == 3) {
                        ui.files_delete_multi = 0;
                        ui.confirm_mode = SD_CONFIRM_DELETE_FILE;
                        ui.confirm_sel = 1;
                        snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s",
                                 ui.files_act_name);
                        snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "/%s", ui.files_dir);
                        confirm_return_view = SD_VIEW_FILE_ACT;
                        ui.view = SD_VIEW_CONFIRM;
                    }
                } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK) {
                    ui.view = SD_VIEW_FILES;
                }
                break;
            case SD_VIEW_SEARCH:
                if (ui.search_busy) {
                    if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK ||
                        (evt.type == DISC_EVT_TAP && ui.srv.ui_style == SD_UI_FROST &&
                         evt.x >= 106 && evt.x <= 254 && evt.y >= 264 && evt.y <= 302))
                        ui.view = SD_VIEW_KEYBOARD;
                } else if (ui.search_count == 0) {
                    if (evt.type == DISC_EVT_TAP || evt.type == DISC_EVT_SWIPE_RIGHT ||
                        evt.type == DISC_EVT_KEY_BACK)
                        ui.view = SD_VIEW_KEYBOARD;
                } else {
                    int is_frost = (ui.srv.ui_style == SD_UI_FROST);
                    int visible = is_frost ? 2 : 3;
                    static const int ys_c[3] = {76, 138, 200};
                    static const int xs_c[3] = {56, 44, 56};
                    static const int ws_c[3] = {248, 272, 248};
                    static const int ys_f[2] = {74, 158};
                    if (evt.type == DISC_EVT_TAP) {
                        if (is_frost && evt.x >= 106 && evt.x <= 254 &&
                            evt.y >= 264 && evt.y <= 302) {
                            ui.view = SD_VIEW_KEYBOARD;
                            break;
                        }
                        for (int i = 0; i < visible; i++) {
                            int rx = is_frost ? 30 : xs_c[i];
                            int rw = is_frost ? 300 : ws_c[i];
                            int ry = is_frost ? ys_f[i] : ys_c[i];
                            int rh = is_frost ? 72 : 54;
                            if (evt.x >= rx && evt.x <= rx + rw &&
                                evt.y >= ry && evt.y <= ry + rh) {
                                int idx = ui.search_scroll + i;
                                if (idx < ui.search_count) {
                                    const sd_search_item_t *it = &ui.search_items[idx];
                                    ui.search_sel = idx;
                                    snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", it->name);
                                    snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "%s", it->full_name);
                                    ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                                    ui.confirm_verified = 0;
                                    ui.confirm_sel = 0;
                                    pending_url[0] = '\0';
                                    snprintf(pending_repo, sizeof(pending_repo), "%s", it->full_name);
                                    pending_pinned_tag[0] = '\0';
                                    snprintf(pending_source, sizeof(pending_source), "github");
                                    pending_is_update = 0;
                                    confirm_return_view = SD_VIEW_SEARCH;
                                    ui.view = SD_VIEW_CONFIRM;
                                }
                                break;
                            }
                        }
                    } else if (evt.type == DISC_EVT_SWIPE_UP || evt.type == DISC_EVT_KEY_DOWN) {
                        if (ui.search_sel < ui.search_count - 1) ui.search_sel++;
                        if (ui.search_sel >= ui.search_scroll + visible) ui.search_scroll++;
                    } else if (evt.type == DISC_EVT_SWIPE_DOWN || evt.type == DISC_EVT_KEY_UP) {
                        if (ui.search_sel > 0) ui.search_sel--;
                        if (ui.search_sel < ui.search_scroll) ui.search_scroll = ui.search_sel;
                    } else if (evt.type == DISC_EVT_KEY_SELECT) {
                        if (ui.search_sel < ui.search_count) {
                            const sd_search_item_t *it = &ui.search_items[ui.search_sel];
                            snprintf(ui.confirm_title, sizeof(ui.confirm_title), "%s", it->name);
                            snprintf(ui.confirm_sub, sizeof(ui.confirm_sub), "%s", it->full_name);
                            ui.confirm_mode = SD_CONFIRM_DOWNLOAD;
                            ui.confirm_verified = 0;
                            ui.confirm_sel = 0;
                            pending_url[0] = '\0';
                            snprintf(pending_repo, sizeof(pending_repo), "%s", it->full_name);
                            pending_pinned_tag[0] = '\0';
                            snprintf(pending_source, sizeof(pending_source), "github");
                            pending_is_update = 0;
                            confirm_return_view = SD_VIEW_SEARCH;
                            ui.view = SD_VIEW_CONFIRM;
                        }
                    } else if (evt.type == DISC_EVT_SWIPE_RIGHT || evt.type == DISC_EVT_KEY_BACK) {
                        ui.view = SD_VIEW_KEYBOARD;
                    }
                }
                break;
            case SD_VIEW_CONFIRM:
                if (evt.type == DISC_EVT_TAP) {
                    int prim_hit = (ui.srv.ui_style == SD_UI_FROST)
                        ? (evt.y >= 236 && evt.x < 180)
                        : (evt.x >= 50 && evt.x <= 174 && evt.y >= 206 && evt.y <= 250);
                    int canc_hit = (ui.srv.ui_style == SD_UI_FROST)
                        ? (evt.y >= 236 && evt.x >= 180)
                        : (evt.x >= 186 && evt.x <= 310 && evt.y >= 206 && evt.y <= 250);
                    if (prim_hit) {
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
                        if (ui.confirm_mode == SD_CONFIRM_DELETE_FILE) {
                            if (ui.files_delete_multi) {
                                int deleted = 0;
                                for (int i = 0; i < ui.files_count; i++) {
                                    sd_file_item_t *it = &ui.files_items[i];
                                    if (it->selected && !it->locked) {
                                        char rel[220];
                                        char err[128];
                                        if (ui.files_dir[0])
                                            snprintf(rel, sizeof(rel), "%s/%s",
                                                     ui.files_dir, it->name);
                                        else
                                            snprintf(rel, sizeof(rel), "%s", it->name);
                                        app_mgr_fs_delete(sd_root, rel, err, sizeof(err));
                                        deleted++;
                                    }
                                }
                                ui.files_select_mode = 0;
                                ui.files_sel_count = 0;
                                ui.files_delete_multi = 0;
                                app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                snprintf(ui.files_toast, sizeof(ui.files_toast),
                                         "DELETED %d ITEMS", deleted);
                                ui.view = SD_VIEW_FILES;
                            } else {
                                char rel[220];
                                char err[128];
                                if (ui.files_dir[0])
                                    snprintf(rel, sizeof(rel), "%s/%s", ui.files_dir,
                                             ui.confirm_title);
                                else
                                    snprintf(rel, sizeof(rel), "%s", ui.confirm_title);
                                app_mgr_fs_delete(sd_root, rel, err, sizeof(err));
                                app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                snprintf(ui.files_toast, sizeof(ui.files_toast), "%s",
                                         err[0] ? err : "DELETED");
                                ui.view = SD_VIEW_FILES;
                            }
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
                    } else if (canc_hit) {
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
                        if (ui.confirm_mode == SD_CONFIRM_DELETE_FILE) {
                            if (ui.files_delete_multi) {
                                int deleted = 0;
                                for (int i = 0; i < ui.files_count; i++) {
                                    sd_file_item_t *it = &ui.files_items[i];
                                    if (it->selected && !it->locked) {
                                        char rel[220];
                                        char err[128];
                                        if (ui.files_dir[0])
                                            snprintf(rel, sizeof(rel), "%s/%s",
                                                     ui.files_dir, it->name);
                                        else
                                            snprintf(rel, sizeof(rel), "%s", it->name);
                                        app_mgr_fs_delete(sd_root, rel, err, sizeof(err));
                                        deleted++;
                                    }
                                }
                                ui.files_select_mode = 0;
                                ui.files_sel_count = 0;
                                ui.files_delete_multi = 0;
                                app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                snprintf(ui.files_toast, sizeof(ui.files_toast),
                                         "DELETED %d ITEMS", deleted);
                                ui.view = SD_VIEW_FILES;
                            } else {
                                char rel[220];
                                char err[128];
                                if (ui.files_dir[0])
                                    snprintf(rel, sizeof(rel), "%s/%s", ui.files_dir,
                                             ui.confirm_title);
                                else
                                    snprintf(rel, sizeof(rel), "%s", ui.confirm_title);
                                app_mgr_fs_delete(sd_root, rel, err, sizeof(err));
                                app_mgr_list_dir(sd_root, ui.files_dir, &ui);
                                snprintf(ui.files_toast, sizeof(ui.files_toast), "%s",
                                         err[0] ? err : "DELETED");
                                ui.view = SD_VIEW_FILES;
                            }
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

        if (app_mgr_search_is_active() && app_mgr_search_poll(&ui)) {
            dirty = 1;
            force_draw = 1;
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
        if (ui.srv.mode == SD_MODE_UPLOADING || ui.srv.mode == SD_MODE_DOWNLOADING)
            use_local_event = 0;

        if (now - last_battery >= 5000) {
            int pct = disc_hw_battery_pct();
            int chg = disc_hw_is_charging();
            if (pct >= 0) {
                sd_srv_set_battery(srv, pct, chg);
                if (pct != ui.srv.battery_pct || chg != ui.srv.is_charging) {
                    ui.srv.battery_pct = pct;
                    ui.srv.is_charging = chg;
                    dirty = 1;
                }
            }
            last_battery = now;
        }
        if (now - last_ip_check >= 2000) {
            char cur_ip[64];
            wifi_get_ip(cur_ip, sizeof(cur_ip));
            if (strcmp(cur_ip, ui.srv.ip) != 0) {
                sd_srv_set_ip(srv, cur_ip);
                snprintf(ui.srv.ip, sizeof(ui.srv.ip), "%s", cur_ip);
                dirty = 1;
                force_draw = 1;
            }
            last_ip_check = now;
        }
        if (ui.srv.mode != last_srv_mode) {
            switch (ui.srv.mode) {
            case SD_MODE_UPLOADING:
                ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 0; break;
            case SD_MODE_DOWNLOADING:
                ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 1; break;
            case SD_MODE_EXTRACTING:
                ui.view = SD_VIEW_TRANSFER; ui.transfer_stage = 1; break;
            case SD_MODE_DONE:
                ui.view = SD_VIEW_DONE; break;
            case SD_MODE_ERROR:
                ui.view = SD_VIEW_ERROR; break;
            case SD_MODE_READY:
                if (last_srv_mode == SD_MODE_DOWNLOADING) ui.view = SD_VIEW_DROP;
                break;
            default:
                break;
            }
            last_srv_mode = ui.srv.mode;
            dirty = 1;
        }

        /* --- Render --- */
        uint32_t gen = sd_srv_ui_gen(srv);
        int throttle_ok = (now - last_draw >= (ui.view == SD_VIEW_TRANSFER ? 150 : 100));
        if (first_draw || dirty || force_draw || (gen != last_gen && throttle_ok)) {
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
    sd_ui_style_t ui_style = SD_UI_CLASSIC;
    int force_offline = 0;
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
            theme = (strcmp(t, "light") == 0 || strcmp(t, "joy") == 0)
                        ? SD_THEME_JOY : SD_THEME_GLACIER;
        } else if (strcmp(argv[i], "--ui") == 0 && i + 1 < argc) {
            const char *u = argv[++i];
            ui_style = (strcmp(u, "frost") == 0) ? SD_UI_FROST : SD_UI_CLASSIC;
        } else if (strcmp(argv[i], "--offline") == 0) {
            force_offline = 1;
        } else if (strcmp(argv[i], "--pin") == 0 && i + 1 < argc) {
            pin = argv[++i];
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 2 < argc) {
            screenshot_mode = argv[++i];
            screenshot_out = argv[++i];
        } else if (strcmp(argv[i], "--diskos") == 0) {
            os_set_diskos_override(1);
        } else if (strcmp(argv[i], "--stockos") == 0) {
            os_set_diskos_override(0);
        } else if (strcmp(argv[i], "--diskos-apps-dir") == 0 && i + 1 < argc) {
            os_set_diskos_apps_dir(argv[++i]);
        }
    }

    if (screenshot_mode && screenshot_out) {
        return run_screenshot(screenshot_mode, screenshot_out, theme, ui_style, force_offline);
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