/* SPDX-License-Identifier: MIT */
/* SnowDrop app management: store scan, app list, preflight,
 * removal and the background HTTPS downloader/update job. */
#include "app_mgr.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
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
    if (!ui) return;

    ui->store_count = 3;

    sd_store_item_t *a = &ui->store_items[0];
    sd_str_copy(a->name, sizeof(a->name), "SSH Applet");
    sd_str_copy(a->author, sizeof(a->author), "linuxct");
    sd_str_copy(a->version, sizeof(a->version), "v0.2.0");
    sd_str_copy(a->repo, sizeof(a->repo), "linuxct/snowsky-disc-ssh-applet");
    sd_str_copy(a->url, sizeof(a->url),
                "https://github.com/linuxct/snowsky-disc-ssh-applet/releases/download/v0.2.0/disc-ssh.zip");
    a->icon_kind = 0;
    a->verified = 1;
    a->on_disc = 0;

    sd_store_item_t *b = &ui->store_items[1];
    sd_str_copy(b->name, sizeof(b->name), "DiscTransfer");
    sd_str_copy(b->author, sizeof(b->author), "JackLiu56");
    sd_str_copy(b->version, sizeof(b->version), "V0.2.2");
    sd_str_copy(b->repo, sizeof(b->repo), "JackLiu56/DiscTransfer");
    sd_str_copy(b->url, sizeof(b->url),
                "https://github.com/JackLiu56/DiscTransfer/releases/download/V0.2.2/DiscTransfer-V0.2.2-TF.zip");
    b->icon_kind = 1;
    b->verified = 1;
    b->on_disc = 0;

    sd_store_item_t *c = &ui->store_items[2];
    sd_str_copy(c->name, sizeof(c->name), "SnowBoy");
    sd_str_copy(c->author, sizeof(c->author), "NightEXP34");
    sd_str_copy(c->version, sizeof(c->version), "v0.1.1");
    sd_str_copy(c->repo, sizeof(c->repo), "NightEXP34/SnowBoy");
    sd_str_copy(c->url, sizeof(c->url),
                "https://github.com/NightEXP34/SnowBoy/releases/download/v0.1.1/SnowBoy-v0.1.1.zip");
    c->icon_kind = 2;
    c->verified = 1;
    c->on_disc = 0;

    if (sd_root) {
        sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/disc-ssh/app.json");
        if (sd_path_exists(path)) a->on_disc = 1;
        if (!a->on_disc) {
            sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/discssh/app.json");
            if (sd_path_exists(path)) a->on_disc = 1;
        }
        sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/disctransfer/app.json");
        if (sd_path_exists(path)) b->on_disc = 1;
        sd_path_join(path, sizeof(path), sd_root, SD_APP_DIR_NAME "/snowboy/app.json");
        if (sd_path_exists(path)) c->on_disc = 1;
    }

    ui->store_on_disc[0] = a->on_disc;
    ui->store_on_disc[1] = b->on_disc;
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
    } else if (strcasecmp(folder, "snowboy") == 0) {
        sd_str_copy(repo_out, rcap, "NightEXP34/SnowBoy");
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
    if (sd_rm_rf(path) != 0) return -1;
    if (os_is_diskos())
        diskos_remove_app_conf(folder);
    return 0;
}

/* ------------------------------------------------------------------ */
/* on-device file manager                                              */
/* ------------------------------------------------------------------ */

static int fm_is_protected(const char *rel)
{
    if (!rel || !*rel) return 0;
    if (!strcmp(rel, "apps/snowdrop")) return 1;
    if (!strncmp(rel, ".snowdrop", 9)) return 1;
    const char *seg = rel;
    while (*seg) {
        const char *slash = strchr(seg, '/');
        size_t len = slash ? (size_t)(slash - seg) : strlen(seg);
        if (len == 9 && !strncmp(seg, ".snowdrop", 9)) return 1;
        if (!slash) break;
        seg = slash + 1;
    }
    return 0;
}

static int fm_name_ok(const char *name)
{
    if (!name || !*name) return 0;
    if (!strcmp(name, "..") || !strcmp(name, "/")) return 0;
    if (strchr(name, '/') || strchr(name, '\\')) return 0;
    if (fm_is_protected(name)) return 0;
    return 1;
}

static void fm_join(char *dst, size_t cap, const char *sd_root, const char *rel)
{
    if (rel && *rel) snprintf(dst, cap, "%s/%s", sd_root, rel);
    else snprintf(dst, cap, "%s", sd_root);
}

int app_mgr_list_dir(const char *sd_root, const char *rel_dir, sd_ui_state_t *ui)
{
    if (!sd_root || !ui) return -1;
    char dir[640];
    fm_join(dir, sizeof(dir), sd_root, rel_dir);
    DIR *d = opendir(dir);
    if (!d) return -1;

    sd_file_item_t items[SD_FILES_MAX];
    int count = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL && count < SD_FILES_MAX) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
        if (!strncmp(de->d_name, ".snowdrop", 9)) continue;
        char full[700];
        snprintf(full, sizeof(full), "%s/%s", dir, de->d_name);
        struct stat st;
        if (stat(full, &st) < 0) continue;
        sd_str_copy(items[count].name, sizeof(items[count].name), de->d_name);
        items[count].size = (uint64_t)st.st_size;
        items[count].is_dir = S_ISDIR(st.st_mode) ? 1 : 0;
        char rel[320];
        if (rel_dir && *rel_dir) snprintf(rel, sizeof(rel), "%s/%s", rel_dir, de->d_name);
        else snprintf(rel, sizeof(rel), "%s", de->d_name);
        items[count].locked = fm_is_protected(rel) ? 1 : 0;
        count++;
    }
    closedir(d);

    for (int i = 1; i < count; i++) {
        sd_file_item_t tmp = items[i];
        int j = i - 1;
        while (j >= 0 &&
               ((items[j].is_dir != tmp.is_dir) ||
                (strcasecmp(items[j].name, tmp.name) > 0))) {
            items[j + 1] = items[j];
            j--;
        }
        items[j + 1] = tmp;
    }

    ui->files_count = count;
    for (int i = 0; i < count; i++) ui->files_items[i] = items[i];
    if (ui->files_sel >= count) ui->files_sel = count > 0 ? count - 1 : 0;
    if (ui->files_sel < 0) ui->files_sel = 0;
    if (ui->files_scroll >= count) ui->files_scroll = count > 0 ? count - 1 : 0;
    if (ui->files_scroll < 0) ui->files_scroll = 0;
    return 0;
}

int app_mgr_fs_mkdir(const char *sd_root, const char *rel_dir, const char *name,
                     char *err, size_t cap)
{
    if (!sd_root || !name || !fm_name_ok(name)) {
        sd_str_copy(err, cap, "BAD NAME");
        return -1;
    }
    char rel[320];
    if (rel_dir && *rel_dir) snprintf(rel, sizeof(rel), "%s/%s", rel_dir, name);
    else snprintf(rel, sizeof(rel), "%s", name);
    if (fm_is_protected(rel)) {
        sd_str_copy(err, cap, "PROTECTED PATH");
        return -1;
    }
    char abs[640];
    fm_join(abs, sizeof(abs), sd_root, rel);
    struct stat st;
    if (stat(abs, &st) == 0) {
        sd_str_copy(err, cap, "ALREADY EXISTS");
        return -1;
    }
    if (mkdir(abs, 0755) < 0) {
        sd_str_copy(err, cap, "MKDIR FAILED");
        return -1;
    }
    return 0;
}

int app_mgr_fs_move(const char *sd_root, const char *from_rel, const char *to_rel,
                    char *err, size_t cap)
{
    if (!sd_root || !from_rel || !to_rel || !*from_rel || !*to_rel) {
        sd_str_copy(err, cap, "BAD PATH");
        return -1;
    }
    if (strstr(from_rel, "..") || strstr(to_rel, "..") ||
        from_rel[0] == '/' || to_rel[0] == '/') {
        sd_str_copy(err, cap, "BAD PATH");
        return -1;
    }
    if (fm_is_protected(from_rel) || fm_is_protected(to_rel)) {
        sd_str_copy(err, cap, "PROTECTED PATH");
        return -1;
    }
    char abs_from[640], abs_to[640];
    fm_join(abs_from, sizeof(abs_from), sd_root, from_rel);
    fm_join(abs_to, sizeof(abs_to), sd_root, to_rel);
    struct stat st;
    if (stat(abs_from, &st) < 0) {
        sd_str_copy(err, cap, "NOT FOUND");
        return -1;
    }
    if (stat(abs_to, &st) == 0) {
        sd_str_copy(err, cap, "ALREADY EXISTS");
        return -1;
    }
    size_t flen = strlen(from_rel);
    if (!strncmp(to_rel, from_rel, flen) && to_rel[flen] == '/') {
        sd_str_copy(err, cap, "CANNOT MOVE INTO SELF");
        return -1;
    }
    char parent[640];
    snprintf(parent, sizeof(parent), "%s", abs_to);
    char *slash = strrchr(parent, '/');
    if (slash) *slash = '\0';
    if (slash && mkdir(parent, 0755) < 0 && errno != EEXIST) {
        sd_str_copy(err, cap, "MKDIR FAILED");
        return -1;
    }
    if (rename(abs_from, abs_to) < 0) {
        sd_str_copy(err, cap, "MOVE FAILED");
        return -1;
    }
    return 0;
}

int app_mgr_fs_delete(const char *sd_root, const char *rel_path, char *err, size_t cap)
{
    if (!sd_root || !rel_path || !*rel_path) {
        sd_str_copy(err, cap, "BAD PATH");
        return -1;
    }
    if (strstr(rel_path, "..") || rel_path[0] == '/') {
        sd_str_copy(err, cap, "BAD PATH");
        return -1;
    }
    if (fm_is_protected(rel_path)) {
        sd_str_copy(err, cap, "PROTECTED PATH");
        return -1;
    }
    char abs[640];
    fm_join(abs, sizeof(abs), sd_root, rel_path);
    if (sd_rm_rf(abs) < 0) {
        sd_str_copy(err, cap, "DELETE FAILED");
        return -1;
    }
    return 0;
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
                        "No release .zip (prototype?)");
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

/* ------------------------------------------------------------------ */
/* background GitHub search                                            */
/* ------------------------------------------------------------------ */

#define SD_SEARCH_JSON_PATH "/tmp/sd_search.json"

static pthread_mutex_t g_search_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_search_query[64];
static sd_search_item_t g_search_items[SD_SEARCH_MAX];
static int g_search_count;
static char g_search_err[96];
static int g_search_active;
static int g_search_finished;
static pthread_t g_search_thread;
static int g_search_thread_alive;

static void search_url_encode(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (size_t i = 0; in[i] && o + 4 < cap; i++) {
        char c = in[i];
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-') {
            out[o++] = c;
        } else if (c == ' ') {
            out[o++] = '+';
        }
    }
    out[o] = '\0';
}

/* Parses the GitHub search JSON buffer, appending repos to items.
 * Returns the number of items added. */
static int search_parse_items(const char *buf, sd_search_item_t *items, int max)
{
    const char *p = strstr(buf, "\"items\"");
    if (!p) return 0;
    p = strchr(p, '[');
    if (!p) return 0;
    p++;

    int count = 0;
    while (count < max) {
        const char *fn = strstr(p, "\"full_name\"");
        if (!fn) break;
        fn = strchr(fn, ':');
        if (!fn) break;
        fn = strchr(fn, '"');
        if (!fn) break;
        const char *fn_end = strchr(fn + 1, '"');
        if (!fn_end) break;

        /* stargazers_count must belong to this same repo object: search
         * forward from full_name but stop at the next full_name. */
        const char *sc = strstr(fn_end, "\"stargazers_count\"");
        const char *next_fn = strstr(fn_end + 1, "\"full_name\"");
        int stars = 0;
        if (sc && (!next_fn || sc < next_fn)) {
            sc = strchr(sc, ':');
            if (sc) stars = atoi(sc + 1);
        }

        char full[96];
        size_t flen = (size_t)(fn_end - fn - 1);
        if (flen >= sizeof(full)) flen = sizeof(full) - 1;
        memcpy(full, fn + 1, flen);
        full[flen] = '\0';

        const char *slash = strchr(full, '/');
        sd_search_item_t *it = &items[count];
        if (slash) {
            size_t olen = (size_t)(slash - full);
            if (olen >= sizeof(it->owner)) olen = sizeof(it->owner) - 1;
            memcpy(it->owner, full, olen);
            it->owner[olen] = '\0';
            sd_str_copy(it->name, sizeof(it->name), slash + 1);
        } else {
            it->owner[0] = '\0';
            sd_str_copy(it->name, sizeof(it->name), full);
        }
        sd_str_copy(it->full_name, sizeof(it->full_name), full);
        it->stars = stars;
        count++;

        p = fn_end + 1;
    }
    return count;
}

static void *search_worker(void *arg)
{
    (void)arg;
    char query[64];
    char enc[128];
    char url[320];
    char err[128];

    pthread_mutex_lock(&g_search_mtx);
    snprintf(query, sizeof(query), "%s", g_search_query);
    pthread_mutex_unlock(&g_search_mtx);

    search_url_encode(query, enc, sizeof(enc));
    int ok = 0;
    int found = 0;

    snprintf(url, sizeof(url),
             "https://api.github.com/search/repositories?q=%s+%%22snowsky+disc%%22&sort=stars&per_page=8",
             enc);
    if (https_download(url, SD_SEARCH_JSON_PATH, err, sizeof(err)) == 0) {
        FILE *f = fopen(SD_SEARCH_JSON_PATH, "r");
        if (f) {
            char *buf = (char *)malloc(512 * 1024);
            if (buf) {
                size_t n = fread(buf, 1, 512 * 1024 - 1, f);
                buf[n] = '\0';
                found = search_parse_items(buf, g_search_items, SD_SEARCH_MAX);
                free(buf);
            }
            fclose(f);
        }
        unlink(SD_SEARCH_JSON_PATH);
        ok = 1;
    }

    if (ok && found == 0) {
        /* Fallback: broad query, then case-insensitive substring filter. */
        snprintf(url, sizeof(url),
                 "https://api.github.com/search/repositories?q=%%22snowsky+disc%%22&sort=updated&per_page=30");
        if (https_download(url, SD_SEARCH_JSON_PATH, err, sizeof(err)) == 0) {
            FILE *f = fopen(SD_SEARCH_JSON_PATH, "r");
            if (f) {
                char *buf = (char *)malloc(512 * 1024);
                if (buf) {
                    size_t n = fread(buf, 1, 512 * 1024 - 1, f);
                    buf[n] = '\0';
                    sd_search_item_t tmp[SD_SEARCH_MAX * 4];
                    int tcount = search_parse_items(buf, tmp, (int)(sizeof(tmp) / sizeof(tmp[0])));
                    free(buf);
                    int kept = 0;
                    for (int i = 0; i < tcount && kept < SD_SEARCH_MAX; i++) {
                        if (strcasestr(tmp[i].full_name, query) != NULL)
                            g_search_items[kept++] = tmp[i];
                    }
                    found = kept;
                }
                fclose(f);
            }
            unlink(SD_SEARCH_JSON_PATH);
        }
    }

    pthread_mutex_lock(&g_search_mtx);
    g_search_count = found;
    if (!ok) {
        sd_str_copy(g_search_err, sizeof(g_search_err),
                    err[0] ? err : "Search failed (check Wi-Fi)");
    } else {
        g_search_err[0] = '\0';
    }
    g_search_finished = 1;
    pthread_mutex_unlock(&g_search_mtx);
    return NULL;
}

int app_mgr_search_start(const char *query)
{
    if (!query || !*query) return -1;

    pthread_mutex_lock(&g_search_mtx);
    if (g_search_active) {
        pthread_mutex_unlock(&g_search_mtx);
        return -1;
    }
    sd_str_copy(g_search_query, sizeof(g_search_query), query);
    g_search_count = 0;
    g_search_err[0] = '\0';
    g_search_finished = 0;
    g_search_active = 1;

    if (pthread_create(&g_search_thread, NULL, search_worker, NULL) != 0) {
        g_search_active = 0;
        pthread_mutex_unlock(&g_search_mtx);
        return -1;
    }
    g_search_thread_alive = 1;
    pthread_mutex_unlock(&g_search_mtx);
    return 0;
}

int app_mgr_search_is_active(void)
{
    pthread_mutex_lock(&g_search_mtx);
    int active = g_search_active;
    pthread_mutex_unlock(&g_search_mtx);
    return active;
}

int app_mgr_search_poll(sd_ui_state_t *ui)
{
    pthread_mutex_lock(&g_search_mtx);
    if (!g_search_active || !g_search_finished) {
        pthread_mutex_unlock(&g_search_mtx);
        return 0;
    }

    /* finished is true */
    if (g_search_thread_alive) {
        g_search_thread_alive = 0;
        pthread_mutex_unlock(&g_search_mtx);
        pthread_join(g_search_thread, NULL);
        pthread_mutex_lock(&g_search_mtx);
    }

    g_search_active = 0;

    if (ui) {
        ui->search_count = g_search_count;
        for (int i = 0; i < g_search_count && i < SD_SEARCH_MAX; i++)
            ui->search_items[i] = g_search_items[i];
        sd_str_copy(ui->search_err, sizeof(ui->search_err), g_search_err);
        ui->search_busy = 0;
    }

    pthread_mutex_unlock(&g_search_mtx);
    return 1;
}
