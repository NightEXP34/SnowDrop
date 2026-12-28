/* SPDX-License-Identifier: MIT */
#ifndef SNOWDROP_APP_MGR_H
#define SNOWDROP_APP_MGR_H

#include <stddef.h>
#include <stdint.h>

#include "ui_disc.h"

/* Startup failsafe: removes <sd_root>/.snowdrop-tmp and the stale
 * download archive <sd_root>/.snowdrop-dl.zip. */
void app_mgr_startup_cleanup(const char *sd_root);

/* Refreshes ui->store_on_disc[] from what exists under <sd_root>/apps/. */
void app_mgr_refresh_store(const char *sd_root, sd_ui_state_t *ui);

/* Maps a folder slug to its GitHub repo and source label. */
void app_mgr_resolve_repo(const char *folder, char *repo_out, size_t rcap,
                          char *src_out, size_t scap);

/* Scans <sd_root>/apps/ and fills the APPS view state in ui. */
void app_mgr_refresh_apps(const char *sd_root, sd_ui_state_t *ui);

/* Pre-flight checks before any install/update. Returns 1 when safe,
 * 0 with a human-readable reason in err_out otherwise. */
int app_mgr_preflight_ok(const char *sd_root, char *err_out, size_t cap);

/* Safely removes <sd_root>/apps/<folder>. Rejects empty, "..", "/"
 * and "snowdrop". Returns 0 on success. */
int app_mgr_remove_app(const char *sd_root, const char *folder);

/* Lists <sd_root>/<rel_dir> (or <sd_root> when rel_dir is empty) into
 * ui->files_items sorted folders-first then case-insensitive alpha.
 * Returns 0 on success. */
int app_mgr_list_dir(const char *sd_root, const char *rel_dir, sd_ui_state_t *ui);

/* File manager operations. All reject "..", "/", empty names and
 * protect apps/snowdrop and .snowdrop* paths. Return 0 on success. */
int app_mgr_fs_mkdir(const char *sd_root, const char *rel_dir, const char *name,
                     char *err, size_t cap);
int app_mgr_fs_move(const char *sd_root, const char *from_rel, const char *to_rel,
                    char *err, size_t cap);
int app_mgr_fs_delete(const char *sd_root, const char *rel_path, char *err, size_t cap);

/* Background download / update job descriptor. */
typedef struct {
    const char *sd_root;
    const char *registry_path;
    const char *title;
    const char *url;        /* empty if resolving latest from repo */
    const char *repo;       /* owner/repo */
    const char *cur_tag;    /* installed tag for update comparison */
    const char *pinned_tag; /* tag to record when using pinned URL */
    const char *source;     /* "verified", "github", "self" */
    int is_update;          /* 1 = check tag_name == cur_tag -> UP_TO_DATE */
} app_mgr_job_t;

typedef struct {
    int active;
    int finished;
    int ok;
    int stage;              /* 0=RX, 1=UNZIP */
    int is_safety;
    sd_done_kind_t done_kind;
    uint64_t bytes_done;
    uint64_t bytes_total;
    uint64_t speed_bps;
    char title[48];
    char done_folder[48];
    char msg[128];
} app_mgr_progress_t;

/* Starts a background download/update job. Returns 0 on success,
 * non-zero if a job is already running or the descriptor is invalid. */
int app_mgr_dl_start(const app_mgr_job_t *job);

/* 1 while a job is running. */
int app_mgr_dl_is_active(void);

/* Copies a snapshot into *out. If finished, joins the worker thread and
 * clears active. Returns 1 if a job was active. */
int app_mgr_dl_poll(app_mgr_progress_t *out);

/* Starts a background GitHub "snowsky disc" search for query.
 * Returns 0 on success, non-zero if a search is already running. */
int app_mgr_search_start(const char *query);

/* 1 while a search is running. */
int app_mgr_search_is_active(void);

/* Copies search results into ui->search_items/search_count/search_err and
 * clears ui->search_busy when finished. Returns 1 if a search was active. */
int app_mgr_search_poll(sd_ui_state_t *ui);

#endif /* SNOWDROP_APP_MGR_H */
