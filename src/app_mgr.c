/* SPDX-License-Identifier: GPL-3.0-or-later */
/* SnowDrop app management: store scan, app list, preflight,
 * removal and the background HTTPS downloader/update job. */
#include "app_mgr.h"

#include <ctype.h>
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "disc_hw_stub.h"
#include "https_dl.h"
#include "wifi_mgr.h"
#include "zip_installer.h"

#define SD_APP_DIR_NAME   "apps"
#define SD_DL_ZIP_NAME    ".snowdrop-dl.zip"
#define SD_REL_JSON_PATH  "/tmp/sd_rel.json"

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */

static void sd_path_join(char *dst, size_t cap, const char *a, const char *b)
{
    snprintf(dst, cap, "%s/%s", a, b);
}

static int sd_path_exists(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0;
}

static int sd_is_dir(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static void sd_str_copy(char *dst, size_t cap, const char *src)
{
    if (cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    snprintf(dst, cap, "%s", src);
}

static void sd_strip_v(char *dst, size_t cap, const char *src)
{
    if (!src) { dst[0] = '\0'; return; }
    while (*src == 'v' || *src == 'V') src++;
    sd_str_copy(dst, cap, src);
}

/* ------------------------------------------------------------------ */
/* startup cleanup                                                     */
/* ------------------------------------------------------------------ */

void app_mgr_startup_cleanup(const char *sd_root)
{
    char path[512];
    if (!sd_root || !*sd_root) return;
    zip_cleanup_tmp(sd_root);
    sd_path_join(path, sizeof(path), sd_root, SD_DL_ZIP_NAME);
    unlink(path);
}

/* ------------------------------------------------------------------ */
/* store scan                                                          */
/* ------------------------------------------------------------------ */

void app_mgr_refresh_store(const char *sd_root, sd_ui_state_t *ui)
{
    char path[512];
    if (!sd_root || !ui) return;

    ui->store_on_disc[0] = 0;
    ui->store_on_disc[1] = 0;

    sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/disc-ssh/app.json");
    if (sd_path_exists(path)) ui->store_on_disc[0] = 1;
    if (!ui->store_on_disc[0]) {
        sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/discssh/app.json");
        if (sd_path_exists(path)) ui->store_on_disc[0] = 1;
    }

    sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/disctransfer/app.json");
    if (sd_path_exists(path)) ui->store_on_disc[1] = 1;
}

/* ------------------------------------------------------------------ */
/* repo resolution                                                     */
/* ------------------------------------------------------------------ */

void app_mgr_resolve_repo(const char *folder, char *repo_out, size_t rcap,
                          char *src_out, size_t scap)
{
    if (repo_out && rcap) repo_out[0] = '\0';
    if (src_out && scap) src_out[0] = '\0';
    if (!folder) return;

    if (strcasecmp(folder, "snowdrop") == 0) {
        sd_str_copy(repo_out, rcap, "NightEXP34/SnowDrop");
        sd_str_copy(src_out, scap, "self");
    } else if (strcasecmp(folder, "disc-ssh") == 0 ||
               strcasecmp(folder, "discssh") == 0) {
        sd_str_copy(repo_out, rcap, "linuxct/snowsky-disc-ssh-applet");
        sd_str_copy(src_out, scap, "verified");
    } else if (strcasecmp(folder, "disctransfer") == 0) {
        sd_str_copy(repo_out, rcap, "JackLiu56/DiscTransfer");
        sd_str_copy(src_out, scap, "verified");
    }
}

/* ------------------------------------------------------------------ */
/* app list refresh                                                    */
/* ------------------------------------------------------------------ */

static void sd_clear_app_state(sd_ui_state_t *ui)
{
    ui->app_name[0] = '\0';
    ui->app_folder[0] = '\0';
    ui->app_meta[0] = '\0';
    ui->app_is_self = 0;
    ui->app_can_update = 0;
}

void app_mgr_refresh_apps(const char *sd_root, sd_ui_state_t *ui)
{
    char apps_dir[512];
    char full[640];
    DIR *d;
    struct dirent *de;
    char names[64][64];
    int count = 0;

    if (!sd_root || !ui) return;
    sd_path_join(apps_dir, sizeof(apps_dir), sd_root, SD_APP_DIR_NAME);

    d = opendir(apps_dir);
    if (d) {
        while ((de = readdir(d)) != NULL && count < 64) {
            if (de->d_name[0] == '.') continue; /* skips ".", ".." and dotfiles */
            sd_path_join(full, sizeof(full), apps_dir, de->d_name);
            if (!sd_is_dir(full)) continue;
            sd_str_copy(names[count], sizeof(names[count]), de->d_name);
            count++;
        }
        closedir(d);
    }

    if (count == 0) {
        ui->app_total = 0;
        sd_str_copy(ui->app_name, sizeof(ui->app_name), "No apps yet");
        sd_clear_app_state(ui);
        ui->app_idx = 0;
        return;
    }

    if (ui->app_idx < 0) ui->app_idx = 0;
    if (ui->app_idx >= count) ui->app_idx = count - 1;

    sd_path_join(full, sizeof(full), apps_dir, names[ui->app_idx]);

    zip_app_meta_t meta;
    memset(&meta, 0, sizeof(meta));
    zip_read_meta(full, &meta);

    sd_str_copy(ui->app_name, sizeof(ui->app_name),
                meta.name[0] ? meta.name : names[ui->app_idx]);
    sd_str_copy(ui->app_folder, sizeof(ui->app_folder),
                meta.folder[0] ? meta.folder : names[ui->app_idx]);
    ui->app_is_self = (strcasecmp(meta.folder, "snowdrop") == 0);

    char repo[96];
    char src[24];
    if (meta.repo[0]) {
        sd_str_copy(repo, sizeof(repo), meta.repo);
        sd_str_copy(src, sizeof(src), meta.source);
    } else {
        app_mgr_resolve_repo(names[ui->app_idx], repo, sizeof(repo),
                             src, sizeof(src));
    }
    ui->app_can_update = (repo[0] != '\0');

    if (ui->app_is_self) {
        snprintf(ui->app_meta, sizeof(ui->app_meta), "v" SNOWDROP_VERSION " - Self");
    } else if (meta.tag[0]) {
        const char *label = "Local";
        if (strcmp(src, "verified") == 0) label = "Verified";
        else if (strcmp(src, "github") == 0) label = "GitHub";
        else if (repo[0] && !src[0]) label = "GitHub";
        snprintf(ui->app_meta, sizeof(ui->app_meta), "%s - %s", meta.tag, label);
    } else if (repo[0]) {
        sd_str_copy(ui->app_meta, sizeof(ui->app_meta),
                    strcmp(src, "verified") == 0 ? "Verified" : "GitHub");
    } else {
        sd_str_copy(ui->app_meta, sizeof(ui->app_meta), "Local Drop");
    }

    ui->app_total = count;
}

/* ------------------------------------------------------------------ */
/* preflight                                                           */
/* ------------------------------------------------------------------ */

int app_mgr_preflight_ok(const char *sd_root, char *err_out, size_t cap)
{
    int pct = disc_hw_battery_pct();
    int chg = disc_hw_is_charging();
    uint64_t free_b = 0, total_b = 0;

    if (pct >= 0 && pct <= 8 && !chg) {
        sd_str_copy(err_out, cap, "Battery too low (<=8%)");
        return 0;
    }

    if (sd_root) {
        sd_get_space(sd_root, &free_b, &total_b);
        if (free_b > 0 && free_b < 16ULL * 1024ULL * 1024ULL) {
            sd_str_copy(err_out, cap, "SD card low space (<16 MB)");
            return 0;
        }
    }

    if (err_out && cap) err_out[0] = '\0';
    return 1;
}

/* ------------------------------------------------------------------ */
/* removal                                                             */
/* ------------------------------------------------------------------ */

static int sd_rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0) return 0;

    if (S_ISDIR(st.st_mode)) {
        DIR *d = opendir(path);
        if (!d) return -1;
        struct dirent *de;
        char child[640];
        while ((de = readdir(d)) != NULL) {
            if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                continue;
            snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
            if (sd_rm_rf(child) != 0) { closedir(d); return -1; }
        }
        closedir(d);
        return rmdir(path);
    }
    return unlink(path);
}

int app_mgr_remove_app(const char *sd_root, const char *folder)
{
    char path[640];
    if (!sd_root || !folder || !*folder) return -1;
    if (strcmp(folder, "..") == 0 || strcmp(folder, "/") == 0) return -1;
    if (strcasecmp(folder, "snowdrop") == 0) return -1;

    sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/" );
    size_t base = strlen(path);
    snprintf(path + base, sizeof(path) - base, "%s", folder);

    if (!sd_is_dir(path)) return -1;
    return sd_rm_rf(path);
}

/* ------------------------------------------------------------------ */
/* background download / update job                                    */
/* ------------------------------------------------------------------ */

typedef struct {
    char sd_root[512];
    char registry_path[256];
    char title[48];
    char url[512];
    char repo[96];
    char cur_tag[32];
    char pinned_tag[32];
    char source[24];
    int is_update;
} app_mgr_job_copy_t;

static pthread_mutex_t g_dl_mtx = PTHREAD_MUTEX_INITIALIZER;
static app_mgr_progress_t g_dl_prog;
static app_mgr_job_copy_t g_dl_job;
static pthread_t g_dl_thread;
static int g_dl_thread_alive;

static void dl_set(char *dst, size_t cap, const char *src)
{
    sd_str_copy(dst, cap, src ? src : "");
}

/* Progress callback: records bytes and computes speed with CLOCK_MONOTONIC. */
typedef struct {
    uint64_t last_bytes;
    struct timespec last_ts;
    int started;
} dl_prog_ctx_t;

static void dl_progress_cb(uint64_t done, uint64_t total, void *ctx)
{
    dl_prog_ctx_t *c = (dl_prog_ctx_t *)ctx;
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);

    pthread_mutex_lock(&g_dl_mtx);
    g_dl_prog.bytes_done = done;
    g_dl_prog.bytes_total = total;
    if (!c->started) {
        c->started = 1;
        c->last_bytes = done;
        c->last_ts = now;
    } else {
        double dt = (double)(now.tv_sec - c->last_ts.tv_sec) +
                    (double)(now.tv_nsec - c->last_ts.tv_nsec) / 1e9;
        if (dt >= 0.5) {
            double rate = (double)(done - c->last_bytes) / dt;
            g_dl_prog.speed_bps = (rate > 0.0) ? (uint64_t)rate : 0;
            c->last_bytes = done;
            c->last_ts = now;
        }
    }
    pthread_mutex_unlock(&g_dl_mtx);
}

/* Fetches the latest release JSON and extracts tag_name + first
 * https://github.com/...*.zip browser_download_url. Returns 0 on success. */
static int dl_resolve_latest(const char *repo, char *tag_out, size_t tag_cap,
                             char *url_out, size_t url_cap)
{
    char api[192];
    char err[128];
    snprintf(api, sizeof(api),
             "https://api.github.com/repos/%s/releases/latest", repo);

    if (https_download(api, SD_REL_JSON_PATH, err, sizeof(err)) != 0)
        return -1;

    FILE *f = fopen(SD_REL_JSON_PATH, "r");
    if (!f) return -1;

    char *buf = (char *)malloc(65536);
    if (!buf) {
        fclose(f);
        unlink(SD_REL_JSON_PATH);
        return -1;
    }
    size_t n = fread(buf, 1, 65535, f);
    fclose(f);
    buf[n] = '\0';

    tag_out[0] = '\0';
    url_out[0] = '\0';

    const char *p = strstr(buf, "\"tag_name\"");
    if (p) {
        p = strchr(p, ':');
        if (p) {
            p = strchr(p, '"');
            if (p) {
                const char *end = strchr(p + 1, '"');
                if (end && (size_t)(end - p - 1) < tag_cap) {
                    memcpy(tag_out, p + 1, (size_t)(end - p - 1));
                    tag_out[end - p - 1] = '\0';
                }
            }
        }
    }

    p = buf;
    while ((p = strstr(p, "\"browser_download_url\"")) != NULL) {
        p = strchr(p, ':');
        if (!p) break;
        p = strchr(p, '"');
        if (!p) break;
        const char *end = strchr(p + 1, '"');
        if (!end) break;
        size_t len = (size_t)(end - p - 1);
        if (len + 1 <= url_cap && len > 19 &&
            strncmp(p + 1, "https://github.com/", 19) == 0 &&
            len > 4 && strncmp(end - 4, ".zip", 4) == 0) {
            memcpy(url_out, p + 1, len);
            url_out[len] = '\0';
            break;
        }
        p = end;
    }

    free(buf);
    unlink(SD_REL_JSON_PATH);
    return (url_out[0] != '\0') ? 0 : -1;
}

static void *dl_worker(void *arg)
{
    (void)arg;
    app_mgr_job_copy_t job = g_dl_job; /* snapshot taken under lock in start */
    char dl_path[512];
    char err[128];
    char cur_norm[32];
    char fetch_norm[32];
    char url[512];
    char tag[32];

    snprintf(dl_path, sizeof(dl_path), "%s/%s", job.sd_root, SD_DL_ZIP_NAME);

    const char *use_url = job.url;
    const char *use_tag = job.pinned_tag;

    if (!job.url[0] && job.repo[0]) {
        if (dl_resolve_latest(job.repo, tag, sizeof(tag), url, sizeof(url)) != 0) {
            pthread_mutex_lock(&g_dl_mtx);
            g_dl_prog.ok = 0;
            g_dl_prog.finished = 1;
            sd_str_copy(g_dl_prog.msg, sizeof(g_dl_prog.msg),
                        "Could not resolve latest release");
            pthread_mutex_unlock(&g_dl_mtx);
            return NULL;
        }
        use_url = url;
        use_tag = tag;
    }

    if (job.is_update && job.cur_tag[0] && use_tag[0]) {
        sd_strip_v(cur_norm, sizeof(cur_norm), job.cur_tag);
        sd_strip_v(fetch_norm, sizeof(fetch_norm), use_tag);
        if (strcmp(cur_norm, fetch_norm) == 0) {
            pthread_mutex_lock(&g_dl_mtx);
            g_dl_prog.ok = 1;
            g_dl_prog.done_kind = SD_DONE_UP_TO_DATE;
            snprintf(g_dl_prog.msg, sizeof(g_dl_prog.msg),
                     "Already latest (%s)", use_tag);
            g_dl_prog.finished = 1;
            pthread_mutex_unlock(&g_dl_mtx);
            return NULL;
        }
    }

    pthread_mutex_lock(&g_dl_mtx);
    g_dl_prog.stage = 0; /* RX */
    pthread_mutex_unlock(&g_dl_mtx);

    dl_prog_ctx_t pctx;
    memset(&pctx, 0, sizeof(pctx));
    if (https_download_ex(use_url, dl_path, dl_progress_cb, &pctx,
                          err, sizeof(err)) != 0) {
        pthread_mutex_lock(&g_dl_mtx);
        g_dl_prog.ok = 0;
        g_dl_prog.finished = 1;
        sd_str_copy(g_dl_prog.msg, sizeof(g_dl_prog.msg),
                    err[0] ? err : "Download failed");
        pthread_mutex_unlock(&g_dl_mtx);
        return NULL;
    }

    pthread_mutex_lock(&g_dl_mtx);
    g_dl_prog.stage = 1; /* UNZIP */
    pthread_mutex_unlock(&g_dl_mtx);

    zip_install_result_t res;
    memset(&res, 0, sizeof(res));
    int rc = zip_install_applet(job.sd_root, dl_path, 0,
                                job.registry_path[0] ? job.registry_path : NULL,
                                &res);
    unlink(dl_path);

    pthread_mutex_lock(&g_dl_mtx);
    if (rc == 0) {
        const char *tag_to_write = use_tag[0] ? use_tag : "";
        zip_write_meta(res.install_path, job.repo, tag_to_write, job.source);
        g_dl_prog.ok = 1;
        sd_str_copy(g_dl_prog.done_folder, sizeof(g_dl_prog.done_folder),
                    res.folder_name);
        if (strcasecmp(res.folder_name, "snowdrop") == 0)
            g_dl_prog.done_kind = SD_DONE_SELF_UPDATED;
        else if (res.was_existing)
            g_dl_prog.done_kind = SD_DONE_UPDATED;
        else
            g_dl_prog.done_kind = SD_DONE_NEW_APP;
        snprintf(g_dl_prog.msg, sizeof(g_dl_prog.msg), "%s installed",
                 res.app_name[0] ? res.app_name : job.title);
    } else {
        g_dl_prog.ok = 0;
        g_dl_prog.is_safety = res.is_safety_error;
        sd_str_copy(g_dl_prog.msg, sizeof(g_dl_prog.msg),
                    res.message[0] ? res.message : "Install failed");
    }
    g_dl_prog.finished = 1;
    pthread_mutex_unlock(&g_dl_mtx);
    return NULL;
}

int app_mgr_dl_start(const app_mgr_job_t *job)
{
    if (!job || !job->sd_root || !*job->sd_root) return -1;

    pthread_mutex_lock(&g_dl_mtx);
    if (g_dl_prog.active) {
        pthread_mutex_unlock(&g_dl_mtx);
        return -1;
    }

    dl_set(g_dl_job.sd_root, sizeof(g_dl_job.sd_root), job->sd_root);
    dl_set(g_dl_job.registry_path, sizeof(g_dl_job.registry_path), job->registry_path);
    dl_set(g_dl_job.title, sizeof(g_dl_job.title), job->title);
    dl_set(g_dl_job.url, sizeof(g_dl_job.url), job->url);
    dl_set(g_dl_job.repo, sizeof(g_dl_job.repo), job->repo);
    dl_set(g_dl_job.cur_tag, sizeof(g_dl_job.cur_tag), job->cur_tag);
    dl_set(g_dl_job.pinned_tag, sizeof(g_dl_job.pinned_tag), job->pinned_tag);
    dl_set(g_dl_job.source, sizeof(g_dl_job.source), job->source);
    g_dl_job.is_update = job->is_update;

    memset(&g_dl_prog, 0, sizeof(g_dl_prog));
    sd_str_copy(g_dl_prog.title, sizeof(g_dl_prog.title),
                job->title ? job->title : "Download");
    g_dl_prog.active = 1;

    if (pthread_create(&g_dl_thread, NULL, dl_worker, NULL) != 0) {
        g_dl_prog.active = 0;
        pthread_mutex_unlock(&g_dl_mtx);
        return -1;
    }
    g_dl_thread_alive = 1;
    pthread_mutex_unlock(&g_dl_mtx);
    return 0;
}

int app_mgr_dl_is_active(void)
{
    pthread_mutex_lock(&g_dl_mtx);
    int active = g_dl_prog.active;
    pthread_mutex_unlock(&g_dl_mtx);
    return active;
}

int app_mgr_dl_poll(app_mgr_progress_t *out)
{
    pthread_mutex_lock(&g_dl_mtx);
    if (!g_dl_prog.active) {
        pthread_mutex_unlock(&g_dl_mtx);
        return 0;
    }
    if (out) *out = g_dl_prog;
    int finished = g_dl_prog.finished;
    if (finished && g_dl_thread_alive) {
        g_dl_thread_alive = 0;
        pthread_mutex_unlock(&g_dl_mtx);
        pthread_join(g_dl_thread, NULL);
        pthread_mutex_lock(&g_dl_mtx);
        g_dl_prog.active = 0;
        if (out) *out = g_dl_prog;
        pthread_mutex_unlock(&g_dl_mtx);
    } else {
        pthread_mutex_unlock(&g_dl_mtx);
    }
    return 1;
}
