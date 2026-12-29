/* SPDX-License-Identifier: MIT */
#include "http_server.h"
#include "web_assets.h"
#include "zip_installer.h"
#include "zip_stream.h"
#include "wifi_mgr.h"
#include "disc_hw_stub.h"

#include <arpa/inet.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#define SD_MAX_BODY (128u * 1024u * 1024u)
#define SD_RESERVE (16u * 1024u * 1024u)
#define SD_IOBUF (64u * 1024u)
#define SD_SELFUPDATE_MAX (64u * 1024u * 1024u)
#define SD_DEFAULT_REPO "NightEXP34/SnowDrop"

struct sd_srv {
    pthread_mutex_t lock;
    char sd_root[256];
    char registry_path[256];
    int port;
    int listen_fd;
    volatile int stop_flag;
    sd_srv_status_t st;
    char tokens[4][33];
    int token_next;
    int pin_fails;
    time_t pin_lock_until;
};

/* Minimal JSON string field extractor: finds "key":"value" or "key":true/false. */
static int json_find_str(const char *json, const char *key, char *out, size_t cap)
{
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return 0;
    p++;
    size_t o = 0;
    while (*p && *p != '"' && o + 1 < cap) {
        if (*p == '\\' && p[1]) { p++; }
        out[o++] = *p++;
    }
    out[o] = '\0';
    return 1;
}

/* Extracts "key":["a","b",...] into out[] with escape handling. */
static int json_extract_str_array(const char *json, const char *key, char out[][256], int max_items)
{
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '[') return 0;
    p++;
    int n = 0;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == ',') p++;
        if (*p == ']' || !*p) break;
        if (*p != '"') return n;
        p++;
        if (n >= max_items) {
            while (*p && *p != ']') {
                if (*p == '\\' && p[1]) p++;
                p++;
            }
            return n;
        }
        size_t o = 0;
        while (*p && *p != '"') {
            if (*p == '\\' && p[1]) {
                char c = p[1];
                if (c == 'n') c = '\n';
                else if (c == 't') c = '\t';
                else if (c == 'r') c = '\r';
                out[n][o++] = c;
                p += 2;
                continue;
            }
            if (o + 1 < 256) out[n][o++] = *p;
            p++;
        }
        out[n][o] = '\0';
        n++;
        if (*p == '"') p++;
    }
    return n;
}

static void sd_random_bytes(uint8_t *out, size_t n)
{
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd >= 0) {
        size_t got = 0;
        while (got < n) {
            ssize_t r = read(fd, out + got, n - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        close(fd);
        if (got == n) return;
    }
    for (size_t i = 0; i < n; i++) out[i] = (uint8_t)(rand() & 0xFF);
}

/* Caller holds srv->lock. */
static void sd_rotate_pin_locked(sd_srv_t *srv)
{
    char cand[8];
    do {
        snprintf(cand, sizeof(cand), "%05d", rand() % 100000);
    } while (!strcmp(cand, srv->st.pin));
    snprintf(srv->st.pin, sizeof(srv->st.pin), "%s", cand);
    srv->st.ui_gen++;
}

/* Caller holds srv->lock. */
static void sd_issue_token_locked(sd_srv_t *srv, char out_hex[33])
{
    uint8_t raw[16];
    sd_random_bytes(raw, sizeof(raw));
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 16; i++) {
        out_hex[i * 2] = hex[raw[i] >> 4];
        out_hex[i * 2 + 1] = hex[raw[i] & 0xF];
    }
    out_hex[32] = '\0';
    snprintf(srv->tokens[srv->token_next], 33, "%s", out_hex);
    srv->token_next = (srv->token_next + 1) % 4;
}

static int sd_token_valid(sd_srv_t *srv, const char *tok)
{
    if (!tok || !tok[0]) return 0;
    for (int i = 0; i < 4; i++) {
        if (srv->tokens[i][0] && !strcmp(srv->tokens[i], tok)) return 1;
    }
    return 0;
}

static int write_all(int fd, const void *buf, size_t len)
{
    const char *p = buf;
    while (len > 0) {
        ssize_t n = write(fd, p, len);
        if (n < 0) {
            if (errno == EINTR) continue;
            return -1;
        }
        p += n;
        len -= (size_t)n;
    }
    return 0;
}

static void send_head(int fd, int code, const char *ctype, uint64_t len)
{
    char hdr[256];
    int n = snprintf(hdr, sizeof(hdr),
                     "HTTP/1.1 %d OK\r\n"
                     "Content-Type: %s\r\n"
                     "Content-Length: %llu\r\n"
                     "Cache-Control: no-store, no-cache, must-revalidate\r\n"
                     "Connection: close\r\n"
                     "\r\n",
                     code, ctype, (unsigned long long)len);
    if (n > 0) write_all(fd, hdr, (size_t)n);
}

static void send_json(int fd, int code, const char *body)
{
    send_head(fd, code, "application/json", strlen(body));
    write_all(fd, body, strlen(body));
}

static void json_escape(char *out, size_t cap, const char *in)
{
    size_t o = 0;
    for (; *in && o + 6 < cap; in++) {
        unsigned char c = (unsigned char)*in;
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = (char)c;
        } else if (c < 0x20) {
            o += (size_t)snprintf(out + o, cap - o, "\\u%04x", c);
        } else {
            out[o++] = (char)c;
        }
    }
    out[o] = '\0';
}

static int url_decode(const char *in, char *out, size_t cap)
{
    size_t o = 0;
    for (; *in; in++) {
        unsigned char c = (unsigned char)*in;
        int v;
        if (c == '%' && in[1] && in[2]) {
            char hex[3] = { in[1], in[2], 0 };
            v = (int)strtol(hex, NULL, 16);
            in += 2;
        } else if (c == '+') {
            v = ' ';
        } else {
            v = c;
        }
        if (o + 1 >= cap) return -1;
        out[o++] = (char)v;
    }
    out[o] = '\0';
    return 0;
}

static int path_guard(const char *p)
{
    if (!p || !*p) return 0;
    if (p[0] == '/') return -1;
    if (strstr(p, "..")) return -1;
    if (strchr(p, '\\')) return -1;
    for (const char *q = p; *q; q++)
        if ((unsigned char)*q < 0x20) return -1;
    return 0;
}

static int fat_guard(const char *p)
{
    if (path_guard(p)) return -1;
    if (strpbrk(p, "<>:\"|?*")) return -1;
    return 0;
}

static int mkdir_p(const char *path)
{
    char buf[512];
    size_t len = strlen(path);
    if (len >= sizeof(buf)) return -1;
    memcpy(buf, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (buf[i] == '/') {
            buf[i] = '\0';
            if (mkdir(buf, 0755) < 0 && errno != EEXIST) return -1;
            buf[i] = '/';
        }
    }
    if (mkdir(buf, 0755) < 0 && errno != EEXIST) return -1;
    return 0;
}

static int rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) < 0) return -1;
    if (!S_ISDIR(st.st_mode)) return unlink(path);
    char child[512];
    DIR *d = opendir(path);
    if (!d) return -1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        size_t n = snprintf(child, sizeof(child), "%s/%s", path, e->d_name);
        if (n >= sizeof(child)) { closedir(d); return -1; }
        if (rm_rf(child) < 0) { closedir(d); return -1; }
    }
    closedir(d);
    return rmdir(path);
}

static int count_apps(const char *sd_root)
{
    char dir[300];
    snprintf(dir, sizeof(dir), "%s/apps", sd_root);
    DIR *d = opendir(dir);
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (e->d_name[0] == '.') continue;
        char sub[320];
        snprintf(sub, sizeof(sub), "%s/%s/app.json", dir, e->d_name);
        struct stat st;
        if (stat(sub, &st) == 0 && S_ISREG(st.st_mode)) n++;
    }
    closedir(d);
    return n;
}

static void conf_path(const sd_srv_t *srv, char *out, size_t cap)
{
    snprintf(out, cap, "%s/.snowdrop.conf", srv->sd_root);
}

static void settings_load(sd_srv_t *srv)
{
    char path[300];
    conf_path(srv, path, sizeof(path));
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[160];
    while (fgets(line, sizeof(line), f)) {
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = '\0';
        char *key = line;
        char *val = eq + 1;
        size_t vl = strlen(val);
        while (vl && (val[vl - 1] == '\n' || val[vl - 1] == '\r')) val[--vl] = '\0';
        if (!strcmp(key, "theme")) {
            srv->st.theme = !strcmp(val, "joy") ? SD_THEME_JOY : SD_THEME_GLACIER;
        } else if (!strcmp(key, "ui_style")) {
            srv->st.ui_style = !strcmp(val, "frost") ? SD_UI_FROST : SD_UI_CLASSIC;
        } else if (!strcmp(key, "exp_register")) {
            srv->st.exp_register = val[0] == '1';
        } else if (!strcmp(key, "update_repo") && vl && vl < sizeof(srv->st.update_repo)) {
            memcpy(srv->st.update_repo, val, vl + 1);
        }
    }
    fclose(f);
}

/* Writes .snowdrop.conf atomically: temp file, fsync, rename, fsync dir. */
static int settings_save(const sd_srv_t *srv)
{
    char path[300], tmp[320];
    conf_path(srv, path, sizeof(path));
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) return -1;
    char body[320];
    int n = snprintf(body, sizeof(body),
        "theme=%s\nui_style=%s\nexp_register=%d\nupdate_repo=%s\n",
        srv->st.theme == SD_THEME_JOY ? "joy" : "glacier",
        srv->st.ui_style == SD_UI_FROST ? "frost" : "classic",
        srv->st.exp_register, srv->st.update_repo);
    if (n < 0 || write_all(fd, body, (size_t)n) < 0) { close(fd); unlink(tmp); return -1; }
    fsync(fd);
    close(fd);
    if (rename(tmp, path) < 0) { unlink(tmp); return -1; }
    int dfd = open(srv->sd_root, O_RDONLY);
    if (dfd >= 0) { fsync(dfd); close(dfd); }
    return 0;
}

static void settings_json(const sd_srv_t *srv, char *out, size_t cap)
{
    snprintf(out, cap,
        "{\"theme\":\"%s\",\"ui_style\":\"%s\",\"exp_register\":%s,\"update_repo\":\"%s\",\"version\":\"%s\"}",
        srv->st.theme == SD_THEME_JOY ? "joy" : "glacier",
        srv->st.ui_style == SD_UI_FROST ? "frost" : "classic",
        srv->st.exp_register ? "true" : "false",
        srv->st.update_repo, srv->st.version);
}

static void set_event(sd_srv_t *srv, const char *fmt, ...)
{
    va_list ap;
    pthread_mutex_lock(&srv->lock);
    va_start(ap, fmt);
    vsnprintf(srv->st.last_event, sizeof(srv->st.last_event), fmt, ap);
    va_end(ap);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
}

sd_srv_t *sd_srv_create(const char *sd_root, int port, const char *registry_path)
{
    sd_srv_t *srv = calloc(1, sizeof(*srv));
    if (!srv) return NULL;
    pthread_mutex_init(&srv->lock, NULL);
    snprintf(srv->sd_root, sizeof(srv->sd_root), "%s", sd_root ? sd_root : "");
    snprintf(srv->registry_path, sizeof(srv->registry_path), "%s",
             registry_path ? registry_path : "");
    srv->port = port > 0 ? port : 7273;
    srv->listen_fd = -1;
    srv->st.mode = SD_MODE_READY;
    srv->st.battery_pct = disc_hw_battery_pct();
    srv->st.is_charging = disc_hw_is_charging();
    srv->st.theme = SD_THEME_GLACIER;
    srv->st.exp_register = 0;
    snprintf(srv->st.update_repo, sizeof(srv->st.update_repo), "%s", SD_DEFAULT_REPO);
    snprintf(srv->st.version, sizeof(srv->st.version), "%s", SNOWDROP_VERSION);
    settings_load(srv);

    unsigned char rnd[4] = { 0 };
    int rfd = open("/dev/urandom", O_RDONLY);
    if (rfd >= 0) {
        ssize_t rn = read(rfd, rnd, sizeof(rnd));
        (void)rn;
        close(rfd);
    }
    unsigned int seed = ((unsigned int)rnd[0] << 24) | ((unsigned int)rnd[1] << 16) |
                        ((unsigned int)rnd[2] << 8) | rnd[3];
    srand(seed);
    snprintf(srv->st.pin, sizeof(srv->st.pin), "%05d", rand() % 100000);
    return srv;
}

int sd_srv_start(sd_srv_t *srv)
{
    zip_cleanup_tmp(srv->sd_root);

    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons((uint16_t)srv->port);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 8) < 0) {
        close(fd);
        return -1;
    }
    struct sockaddr_in real;
    memset(&real, 0, sizeof(real));
    socklen_t rl = sizeof(real);
    if (getsockname(fd, (struct sockaddr *)&real, &rl) == 0)
        srv->port = ntohs(real.sin_port);
    srv->st.port = srv->port;
    srv->listen_fd = fd;

    wifi_get_ip(srv->st.ip, sizeof(srv->st.ip));
    sd_get_space(srv->sd_root, &srv->st.sd_free, &srv->st.sd_total);
    srv->st.apps_count = count_apps(srv->sd_root);
    srv->st.ui_gen++;
    return 0;
}

int sd_srv_port(const sd_srv_t *srv) { return srv->port; }

void sd_srv_set_pin(sd_srv_t *srv, const char *pin)
{
    if (!pin || !pin[0]) return;
    pthread_mutex_lock(&srv->lock);
    snprintf(srv->st.pin, sizeof(srv->st.pin), "%s", pin);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
}

void sd_srv_set_theme(sd_srv_t *srv, sd_theme_t theme)
{
    pthread_mutex_lock(&srv->lock);
    srv->st.theme = theme;
    settings_save(srv);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
}

void sd_srv_set_ui_style(sd_srv_t *srv, sd_ui_style_t style)
{
    pthread_mutex_lock(&srv->lock);
    srv->st.ui_style = style;
    settings_save(srv);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
}

void sd_srv_set_exp_register(sd_srv_t *srv, int enabled)
{
    pthread_mutex_lock(&srv->lock);
    srv->st.exp_register = enabled ? 1 : 0;
    settings_save(srv);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
}

void sd_srv_set_ip(sd_srv_t *srv, const char *ip)
{
    if (!ip) ip = "";
    pthread_mutex_lock(&srv->lock);
    if (strcmp(srv->st.ip, ip) != 0) {
        snprintf(srv->st.ip, sizeof(srv->st.ip), "%s", ip);
        srv->st.ui_gen++;
    }
    pthread_mutex_unlock(&srv->lock);
}

void sd_srv_set_battery(sd_srv_t *srv, int pct, int is_charging)
{
    pthread_mutex_lock(&srv->lock);
    if (srv->st.battery_pct != pct || srv->st.is_charging != is_charging) {
        srv->st.battery_pct = pct;
        srv->st.is_charging = is_charging;
        srv->st.ui_gen++;
    }
    pthread_mutex_unlock(&srv->lock);
}

void sd_srv_stop(sd_srv_t *srv)
{
    srv->stop_flag = 1;
    if (srv->listen_fd >= 0) shutdown(srv->listen_fd, SHUT_RDWR);
}

void sd_srv_destroy(sd_srv_t *srv)
{
    if (!srv) return;
    if (srv->listen_fd >= 0) close(srv->listen_fd);
    pthread_mutex_destroy(&srv->lock);
    free(srv);
}

void sd_srv_get_status(const sd_srv_t *srv, sd_srv_status_t *out)
{
    sd_srv_t *m = (sd_srv_t *)srv;
    pthread_mutex_lock(&m->lock);
    *out = m->st;
    pthread_mutex_unlock(&m->lock);
}

uint32_t sd_srv_ui_gen(const sd_srv_t *srv)
{
    return srv->st.ui_gen;
}
typedef struct {
    char method[8];
    char path[512];
    char query[512];
    uint64_t content_length;
    char pin[16];
    char token[40];
} http_req_t;

static int read_line(int fd, char *buf, size_t cap)
{
    size_t o = 0;
    while (o + 1 < cap) {
        char c;
        ssize_t n = read(fd, &c, 1);
        if (n <= 0) return o ? (int)o : -1;
        if (c == '\n') { buf[o] = '\0'; return (int)o; }
        if (c != '\r') buf[o++] = c;
    }
    return -1;
}

static int parse_request(int fd, http_req_t *req)
{
    char line[1024];
    if (read_line(fd, line, sizeof(line)) < 0) return -1;
    char *sp = strchr(line, ' ');
    if (!sp) return -1;
    *sp = '\0';
    snprintf(req->method, sizeof(req->method), "%s", line);
    char *uri = sp + 1;
    sp = strchr(uri, ' ');
    if (!sp) return -1;
    *sp = '\0';
    char *qm = strchr(uri, '?');
    if (qm) {
        *qm = '\0';
        snprintf(req->query, sizeof(req->query), "%s", qm + 1);
    } else {
        req->query[0] = '\0';
    }
    snprintf(req->path, sizeof(req->path), "%s", uri);
    req->content_length = 0;
    req->pin[0] = '\0';
    req->token[0] = '\0';
    for (;;) {
        if (read_line(fd, line, sizeof(line)) < 0) return -1;
        if (!line[0]) break;
        if (!strncasecmp(line, "Content-Length:", 15)) {
            const char *v = line + 15;
            while (*v == ' ' || *v == ':') v++;
            req->content_length = strtoull(v, NULL, 10);
        } else if (!strncasecmp(line, "X-SnowDrop-Pin:", 15)) {
            const char *v = line + 15;
            while (*v == ' ' || *v == ':') v++;
            snprintf(req->pin, sizeof(req->pin), "%s", v);
        } else if (!strncasecmp(line, "X-SnowDrop-Token:", 17)) {
            const char *v = line + 17;
            while (*v == ' ' || *v == ':') v++;
            snprintf(req->token, sizeof(req->token), "%s", v);
        }
    }
    return 0;
}

/* Constant-time comparison of the request PIN against the session PIN. */
static int check_pin(const sd_srv_t *srv, const char *pin_str)
{
    if (!pin_str || !pin_str[0]) return 0;
    unsigned char a = 0, b = 0;
    size_t n = strlen(srv->st.pin);
    for (size_t i = 0; i < n; i++) {
        a |= (unsigned char)pin_str[i];
        b |= (unsigned char)srv->st.pin[i];
    }
    return pin_str[n] == '\0' && (a ^ b) == 0;
}

static void drain_body(int fd, uint64_t len)
{
    char buf[SD_IOBUF];
    while (len > 0) {
        size_t want = len > sizeof(buf) ? sizeof(buf) : (size_t)len;
        ssize_t n = read(fd, buf, want);
        if (n <= 0) break;
        len -= (uint64_t)n;
    }
}

static const char *query_get(const http_req_t *req, const char *key, char *out, size_t cap)
{
    size_t klen = strlen(key);
    const char *p = req->query;
    while (*p) {
        const char *amp = strchr(p, '&');
        size_t seg = amp ? (size_t)(amp - p) : strlen(p);
        if (seg > klen && !memcmp(p, key, klen) && p[klen] == '=') {
            char enc[512];
            size_t clen = seg - klen - 1;
            if (clen >= sizeof(enc)) clen = sizeof(enc) - 1;
            memcpy(enc, p + klen + 1, clen);
            enc[clen] = '\0';
            if (url_decode(enc, out, cap) < 0) return NULL;
            return out;
        }
        if (!amp) break;
        p = amp + 1;
    }
    return NULL;
}

static void handle_index(int fd)
{
    send_head(fd, 200, "text/html; charset=utf-8", SNOWDROP_INDEX_HTML_LEN);
    write_all(fd, SNOWDROP_INDEX_HTML, SNOWDROP_INDEX_HTML_LEN);
}

static void handle_status(sd_srv_t *srv, int fd)
{
    char body[896];
    pthread_mutex_lock(&srv->lock);
    int n = snprintf(body, sizeof(body),
        "{\"ip\":\"%s\",\"port\":%d,\"sd_root\":\"%s\",\"sd_free\":%llu,"
        "\"sd_total\":%llu,\"battery_pct\":%d,\"is_charging\":%d,"
        "\"apps_count\":%d,\"mode\":%d,\"last_event\":\"%s\","
        "\"theme\":\"%s\",\"ui_style\":\"%s\",\"version\":\"%s\",\"os\":\"%s\",\"pin_required\":true}",
        srv->st.ip, srv->port, srv->sd_root,
        (unsigned long long)srv->st.sd_free,
        (unsigned long long)srv->st.sd_total,
        srv->st.battery_pct, srv->st.is_charging,
        srv->st.apps_count, (int)srv->st.mode, srv->st.last_event,
        srv->st.theme == SD_THEME_JOY ? "joy" : "glacier",
        srv->st.ui_style == SD_UI_FROST ? "frost" : "classic",
        srv->st.version,
        os_is_diskos() ? "diskos" : "stockos");
    pthread_mutex_unlock(&srv->lock);
    if (n > 0) send_json(fd, 200, body);
}

static void handle_catalog(int fd)
{
    static const char body[] =
        "[{\"name\":\"SSH Applet\",\"author\":\"linuxct\","
        "\"repo_slug\":\"linuxct/snowsky-disc-ssh-applet\",\"verified\":true,"
        "\"verified_tag\":\"v0.2.0\",\"verified_commit\":\"101aa41c\","
        "\"audit_note\":\"Key-only Ed25519 SSH; opens root shell on port 2222\","
        "\"repo\":\"https://github.com/linuxct/snowsky-disc-ssh-applet\","
        "\"zip_url\":\"\"},"
        "{\"name\":\"DiscTransfer\",\"author\":\"JackLiu56\","
        "\"repo_slug\":\"JackLiu56/DiscTransfer\",\"verified\":true,"
        "\"verified_tag\":\"V0.2.2\",\"verified_commit\":\"e12fb229\","
        "\"audit_note\":\"No telemetry; wlan0-only SFTP with os.Root path jail\","
        "\"repo\":\"https://github.com/JackLiu56/DiscTransfer\","
        "\"zip_url\":\"\"},"
        "{\"name\":\"SnowBoy\",\"author\":\"NightEXP34\","
        "\"repo_slug\":\"NightEXP34/SnowBoy\",\"verified\":true,"
        "\"verified_tag\":\"v0.1.1\",\"verified_commit\":\"3031112a\","
        "\"audit_note\":\"Offline GB/GBC/GBA emulator (gambatte + gpsp); local /ROMs saves only, no network\","
        "\"repo\":\"https://github.com/NightEXP34/SnowBoy\","
        "\"zip_url\":\"\"}]";
    send_json(fd, 200, body);
}

static void handle_apps(sd_srv_t *srv, int fd)
{
    char dir[300];
    snprintf(dir, sizeof(dir), "%s/apps", srv->sd_root);
    DIR *d = opendir(dir);
    char body[4096];
    size_t o = 0;
    body[o++] = '[';
    if (d) {
        struct dirent *e;
        int first = 1;
        while ((e = readdir(d)) != NULL && o < sizeof(body) - 256) {
            if (e->d_name[0] == '.') continue;
            char sub[320];
            snprintf(sub, sizeof(sub), "%s/%s/app.json", dir, e->d_name);
            struct stat st;
            if (stat(sub, &st) < 0 || !S_ISREG(st.st_mode)) continue;
            FILE *f = fopen(sub, "rb");
            if (!f) continue;
            char json[2048];
            size_t rn = fread(json, 1, sizeof(json) - 1, f);
            fclose(f);
            json[rn] = '\0';
            char name[128] = "", exe[128] = "";
            const char *p = strstr(json, "\"name\"");
            if (p) {
                p = strchr(p + 6, ':');
                if (p) {
                    p = strchr(p + 1, '"');
                    if (p) {
                        const char *q = strchr(p + 1, '"');
                        if (q && (size_t)(q - p - 1) < sizeof(name)) {
                            memcpy(name, p + 1, (size_t)(q - p - 1));
                            name[q - p - 1] = '\0';
                        }
                    }
                }
            }
            p = strstr(json, "\"executable\"");
            if (p) {
                p = strchr(p + 12, ':');
                if (p) {
                    p = strchr(p + 1, '"');
                    if (p) {
                        const char *q = strchr(p + 1, '"');
                        if (q && (size_t)(q - p - 1) < sizeof(exe)) {
                            memcpy(exe, p + 1, (size_t)(q - p - 1));
                            exe[q - p - 1] = '\0';
                        }
                    }
                }
            }
            char ename[256], eexe[256];
            json_escape(ename, sizeof(ename), name);
            json_escape(eexe, sizeof(eexe), exe);
            o += (size_t)snprintf(body + o, sizeof(body) - o,
                "%s{\"folder\":\"%s\",\"name\":\"%s\",\"executable\":\"%s\"}",
                first ? "" : ",", e->d_name, ename, eexe);
            first = 0;
        }
        closedir(d);
    }
    body[o++] = ']';
    body[o] = '\0';
    send_json(fd, 200, body);
}

/* Shared PIN gate for destructive Web actions. Returns 1 when the PIN
 * matched (and was rotated); on failure sends the HTTP reply itself.
 * Uses 403 (not 401) so the browser keeps its paired session token. */
static int sd_verify_and_rotate_pin(sd_srv_t *srv, const char *pin, int fd)
{
    pthread_mutex_lock(&srv->lock);
    if (time(NULL) < srv->pin_lock_until) {
        pthread_mutex_unlock(&srv->lock);
        send_json(fd, 429,
            "{\"ok\":false,\"error\":\"Too many tries. Wait 3s and check new PIN.\"}");
        return 0;
    }
    if (check_pin(srv, pin)) {
        srv->pin_fails = 0;
        sd_rotate_pin_locked(srv);
        pthread_mutex_unlock(&srv->lock);
        return 1;
    }
    srv->pin_fails++;
    if (srv->pin_fails >= 5) {
        srv->pin_lock_until = time(NULL) + 3;
        srv->pin_fails = 0;
        sd_rotate_pin_locked(srv);
        pthread_mutex_unlock(&srv->lock);
        send_json(fd, 429,
            "{\"ok\":false,\"error\":\"Too many tries. Wait 3s and check new PIN.\"}");
        return 0;
    }
    pthread_mutex_unlock(&srv->lock);
    send_json(fd, 403, "{\"ok\":false,\"error\":\"Invalid PIN. Check Disc screen.\"}");
    return 0;
}

static void handle_delete_app(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char folder[128];
    if (!query_get(req, "name", folder, sizeof(folder)) || !folder[0] ||
        path_guard(folder) || strchr(folder, '/')) {
        send_json(fd, 400, "{\"error\":\"bad_name\"}");
        return;
    }
    char pin[16];
    if (!query_get(req, "pin", pin, sizeof(pin)) || !pin[0])
        snprintf(pin, sizeof(pin), "%s", req->pin);
    if (!sd_verify_and_rotate_pin(srv, pin, fd)) return;
    char target[320];
    snprintf(target, sizeof(target), "%s/apps/%s", srv->sd_root, folder);
    struct stat st;
    if (stat(target, &st) < 0) {
        send_json(fd, 404, "{\"error\":\"not_found\"}");
        return;
    }
    if (rm_rf(target) < 0) {
        send_json(fd, 500, "{\"error\":\"delete_failed\"}");
        return;
    }
    if (os_is_diskos())
        diskos_remove_app_conf(folder);
    pthread_mutex_lock(&srv->lock);
    srv->st.apps_count = count_apps(srv->sd_root);
    pthread_mutex_unlock(&srv->lock);
    set_event(srv, "deleted app %s", folder);
    send_json(fd, 200, "{\"ok\":true}");
}
static void handle_install_zip(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char name[128];
    if (!query_get(req, "name", name, sizeof(name)) || !name[0] || fat_guard(name)) {
        send_json(fd, 400, "{\"error\":\"bad_name\"}");
        return;
    }
    char exps[8] = "0";
    query_get(req, "exp", exps, sizeof(exps));
    int exp = exps[0] == '1';

    if (req->content_length > SD_MAX_BODY) {
        send_json(fd, 413, "{\"error\":\"too_large\"}");
        return;
    }
    uint64_t free_b, total_b;
    sd_get_space(srv->sd_root, &free_b, &total_b);
    if (free_b < req->content_length * 2 + SD_RESERVE) {
        send_json(fd, 507, "{\"error\":\"insufficient_storage\"}");
        return;
    }

    char tmpdir[300], tmp_zip[340];
    snprintf(tmpdir, sizeof(tmpdir), "%s/.snowdrop-tmp", srv->sd_root);
    snprintf(tmp_zip, sizeof(tmp_zip), "%s/upload_%d.zip", tmpdir, (int)getpid());
    if (mkdir_p(tmpdir) < 0) {
        send_json(fd, 500, "{\"error\":\"mkdir_failed\"}");
        return;
    }
    int out = open(tmp_zip, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        send_json(fd, 500, "{\"error\":\"open_failed\"}");
        return;
    }

    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_UPLOADING;
    snprintf(srv->st.active_name, sizeof(srv->st.active_name), "%s", name);
    srv->st.bytes_done = 0;
    srv->st.bytes_total = req->content_length;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);

    char buf[SD_IOBUF];
    uint64_t done = 0;
    struct timeval t_prev, t_now;
    gettimeofday(&t_prev, NULL);
    uint64_t last_ui = 0;
    int ok = 1;
    while (done < req->content_length) {
        size_t want = req->content_length - done;
        if (want > sizeof(buf)) want = sizeof(buf);
        ssize_t n = read(fd, buf, want);
        if (n <= 0) { ok = 0; break; }
        if (write_all(out, buf, (size_t)n) < 0) { ok = 0; break; }
        done += (uint64_t)n;
        gettimeofday(&t_now, NULL);
        double dt = (t_now.tv_sec - t_prev.tv_sec) +
                    (t_now.tv_usec - t_prev.tv_usec) / 1e6;
        if (dt > 0.0) {
            uint64_t inst = (uint64_t)((double)n / dt);
            pthread_mutex_lock(&srv->lock);
            srv->st.speed_bps = srv->st.speed_bps ? (srv->st.speed_bps * 7 + inst) / 8 : inst;
            srv->st.bytes_done = done;
            pthread_mutex_unlock(&srv->lock);
        }
        gettimeofday(&t_prev, NULL);
        if (done - last_ui >= 256u * 1024u) {
            last_ui = done;
            pthread_mutex_lock(&srv->lock);
            srv->st.ui_gen++;
            pthread_mutex_unlock(&srv->lock);
        }
    }
    fsync(out);
    close(out);

    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_EXTRACTING;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);

    zip_install_result_t res;
    memset(&res, 0, sizeof(res));
    if (ok)
        zip_install_applet(srv->sd_root, tmp_zip, exp,
                           srv->registry_path[0] ? srv->registry_path : NULL,
                           &res);
    unlink(tmp_zip);

    char body[768];
    char ename[128], efolder[128], eexe[128], emsg[256];
    json_escape(ename, sizeof(ename), res.app_name);
    json_escape(efolder, sizeof(efolder), res.folder_name);
    json_escape(eexe, sizeof(eexe), res.executable);
    json_escape(emsg, sizeof(emsg), res.message);
    int n = snprintf(body, sizeof(body),
        "{\"ok\":%s,\"app_name\":\"%s\",\"folder_name\":\"%s\",\"executable\":\"%s\","
        "\"registered_experimental\":%s,\"message\":\"%s\"}",
        res.ok ? "true" : "false", ename, efolder, eexe,
        res.registered_experimental ? "true" : "false", emsg);

    pthread_mutex_lock(&srv->lock);
    srv->st.apps_count = count_apps(srv->sd_root);
    srv->st.mode = res.ok ? SD_MODE_DONE : SD_MODE_ERROR;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    set_event(srv, "install %s: %s", name, res.ok ? "ok" : "failed");

    if (n > 0) send_json(fd, res.ok ? 200 : 400, body);
}

/* Rejects "..", leading "/", null bytes and SnowDrop-owned paths. */
static int fs_is_protected(const char *rel)
{
    if (!rel || !*rel) return 0;
    if (!strcmp(rel, "apps/snowdrop") || !strcmp(rel, "apps\\snowdrop")) return 1;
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

/* Strips leading/trailing slashes in place; returns 0 on success. */
static int fs_strip_slashes(char *p)
{
    size_t len = strlen(p);
    while (len > 0 && p[len - 1] == '/') p[--len] = '\0';
    if (p[0] == '/') {
        memmove(p, p + 1, len);
    }
    return 0;
}

/* GET /api/dirs: recursive folder listing up to depth 2 for the upload
 * destination picker. Always includes "" (root) as the first entry. */
typedef struct { char rel[256]; } dir_entry_t;

static int dir_entry_cmp(const void *a, const void *b)
{
    return strcmp(((const dir_entry_t *)a)->rel, ((const dir_entry_t *)b)->rel);
}

static void scan_dirs(const char *abs, const char *rel, int depth,
                      dir_entry_t *out, int *count)
{
    if (*count >= 128 || depth > 2) return;
    DIR *d = opendir(abs);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && *count < 128) {
        if (e->d_name[0] == '.') continue;
        char cabs[512], crel[256];
        snprintf(cabs, sizeof(cabs), "%s/%s", abs, e->d_name);
        if (rel[0]) snprintf(crel, sizeof(crel), "%s/%s", rel, e->d_name);
        else snprintf(crel, sizeof(crel), "%s", e->d_name);
        if (fs_is_protected(crel)) continue;
        struct stat st;
        if (stat(cabs, &st) < 0 || !S_ISDIR(st.st_mode)) continue;
        snprintf(out[*count].rel, sizeof(out[*count].rel), "%s", crel);
        (*count)++;
        scan_dirs(cabs, crel, depth + 1, out, count);
    }
    closedir(d);
}

static void handle_dirs(sd_srv_t *srv, int fd)
{
    static dir_entry_t entries[128];
    int count = 0;
    scan_dirs(srv->sd_root, "", 1, entries, &count);
    qsort(entries, (size_t)count, sizeof(entries[0]), dir_entry_cmp);
    char body[16384];
    size_t o = 0;
    body[o++] = '[';
    body[o++] = '"';
    body[o++] = '"';
    for (int i = 0; i < count && o < sizeof(body) - 520; i++) {
        char esc[512];
        json_escape(esc, sizeof(esc), entries[i].rel);
        int nw = snprintf(body + o, sizeof(body) - o - 2, ",\"%s\"", esc);
        if (nw > 0 && o + (size_t)nw < sizeof(body) - 2)
            o += (size_t)nw;
        else
            break;
    }
    body[o++] = ']';
    body[o] = '\0';
    send_json(fd, 200, body);
}

static void handle_files(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char dirrel[256] = "";
    char tmp[256];
    if (query_get(req, "dir", tmp, sizeof(tmp)))
        snprintf(dirrel, sizeof(dirrel), "%s", tmp);
    if (path_guard(dirrel) || fs_is_protected(dirrel)) {
        send_json(fd, 400, "{\"error\":\"bad_dir\"}");
        return;
    }
    char dir[300];
    if (dirrel[0]) snprintf(dir, sizeof(dir), "%s/%s", srv->sd_root, dirrel);
    else snprintf(dir, sizeof(dir), "%s", srv->sd_root);
    DIR *d = opendir(dir);
    if (!d) {
        send_json(fd, 404, "{\"error\":\"not_found\"}");
        return;
    }
    char body[4096];
    size_t o = 0;
    body[o++] = '[';
    int first = 1;
    struct dirent *e;
    while ((e = readdir(d)) != NULL && o < sizeof(body) - 160) {
        if (e->d_name[0] == '.') continue;
        char full[340];
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(full, &st) < 0) continue;
        char ename[256];
        json_escape(ename, sizeof(ename), e->d_name);
        o += (size_t)snprintf(body + o, sizeof(body) - o,
            "%s{\"name\":\"%s\",\"is_dir\":%s,\"size\":%lld}",
            first ? "" : ",", ename,
            S_ISDIR(st.st_mode) ? "true" : "false",
            (long long)st.st_size);
        first = 0;
    }
    closedir(d);
    body[o++] = ']';
    body[o] = '\0';
    send_json(fd, 200, body);
}

static void handle_upload(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char dirrel[256] = "", name[128];
    char tmp[256];
    if (query_get(req, "dir", tmp, sizeof(tmp)))
        snprintf(dirrel, sizeof(dirrel), "%s", tmp);
    if (!query_get(req, "name", name, sizeof(name)) || !name[0] || fat_guard(name)) {
        send_json(fd, 400, "{\"error\":\"bad_params\"}");
        return;
    }
    fs_strip_slashes(dirrel);
    if (path_guard(dirrel) || fs_is_protected(dirrel)) {
        send_json(fd, 400, "{\"error\":\"bad_params\"}");
        return;
    }
    char combined[300];
    if (dirrel[0]) snprintf(combined, sizeof(combined), "%s/%s", dirrel, name);
    else snprintf(combined, sizeof(combined), "%s", name);
    if (fs_is_protected(combined)) {
        send_json(fd, 400, "{\"error\":\"bad_params\"}");
        return;
    }
    uint64_t free_b, total_b;
    sd_get_space(srv->sd_root, &free_b, &total_b);
    if (free_b < req->content_length + SD_RESERVE) {
        send_json(fd, 507, "{\"error\":\"insufficient_storage\"}");
        return;
    }
    char dst[512];
    if (dirrel[0]) snprintf(dst, sizeof(dst), "%s/%s/%s", srv->sd_root, dirrel, name);
    else snprintf(dst, sizeof(dst), "%s/%s", srv->sd_root, name);
    char parent[512];
    snprintf(parent, sizeof(parent), "%s", dst);
    char *slash = strrchr(parent, '/');
    if (slash) *slash = '\0';
    else snprintf(parent, sizeof(parent), "%s", srv->sd_root);
    if (mkdir_p(parent) < 0) {
        send_json(fd, 500, "{\"error\":\"mkdir_failed\"}");
        return;
    }
    char part[520];
    snprintf(part, sizeof(part), "%s.snowdrop-part", dst);
    int out = open(part, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        send_json(fd, 500, "{\"error\":\"open_failed\"}");
        return;
    }
    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_UPLOADING;
    snprintf(srv->st.active_name, sizeof(srv->st.active_name), "%s", name);
    srv->st.bytes_done = 0;
    srv->st.bytes_total = req->content_length;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);

    char buf[SD_IOBUF];
    uint64_t done = 0;
    int ok = 1;
    uint64_t last_update_ms = 0, last_bytes = 0;
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    last_update_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
    while (done < req->content_length) {
        size_t want = req->content_length - done;
        if (want > sizeof(buf)) want = sizeof(buf);
        ssize_t n = read(fd, buf, want);
        if (n <= 0) { ok = 0; break; }
        if (write_all(out, buf, (size_t)n) < 0) { ok = 0; break; }
        done += (uint64_t)n;
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t now_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
        if (now_ms - last_update_ms >= 150) {
            pthread_mutex_lock(&srv->lock);
            srv->st.bytes_done = done;
            uint64_t delta = done >= last_bytes ? (done - last_bytes) : 0;
            srv->st.speed_bps = delta * 1000 / (now_ms - last_update_ms);
            srv->st.ui_gen++;
            pthread_mutex_unlock(&srv->lock);
            last_bytes = done;
            last_update_ms = now_ms;
        }
    }
    fsync(out);
    close(out);
    if (!ok) {
        unlink(part);
        pthread_mutex_lock(&srv->lock);
        srv->st.mode = SD_MODE_READY;
        srv->st.speed_bps = 0;
        srv->st.ui_gen++;
        pthread_mutex_unlock(&srv->lock);
        send_json(fd, 500, "{\"error\":\"read_failed\"}");
        return;
    }
    if (rename(part, dst) < 0) {
        unlink(part);
        pthread_mutex_lock(&srv->lock);
        srv->st.mode = SD_MODE_READY;
        srv->st.speed_bps = 0;
        srv->st.ui_gen++;
        pthread_mutex_unlock(&srv->lock);
        send_json(fd, 500, "{\"error\":\"rename_failed\"}");
        return;
    }
    int pfd = open(parent, O_RDONLY);
    if (pfd >= 0) { fsync(pfd); close(pfd); }

    char body[128];
    int n = snprintf(body, sizeof(body), "{\"ok\":true,\"size\":%llu}",
                     (unsigned long long)done);
    pthread_mutex_lock(&srv->lock);
    srv->st.bytes_done = done;
    srv->st.speed_bps = 0;
    srv->st.mode = SD_MODE_DONE;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    set_event(srv, "uploaded %s", name);
    if (n > 0) send_json(fd, 200, body);
}

static void read_body(int fd, const http_req_t *req, char *out, size_t cap)
{
    size_t o = 0;
    char buf[SD_IOBUF];
    uint64_t remaining = req->content_length;
    while (o + 1 < cap && remaining > 0) {
        size_t want = remaining;
        if (want > sizeof(buf)) want = sizeof(buf);
        if (want > cap - 1 - o) want = cap - 1 - o;
        ssize_t n = read(fd, buf, want);
        if (n <= 0) break;
        memcpy(out + o, buf, (size_t)n);
        o += (size_t)n;
        remaining -= (uint64_t)n;
    }
    out[o] = '\0';
}

static void handle_files_mkdir(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[512];
    read_body(fd, req, body, sizeof(body));
    char rel[256];
    if (!json_find_str(body, "path", rel, sizeof(rel)) || !rel[0]) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    fs_strip_slashes(rel);
    if (path_guard(rel) || fs_is_protected(rel)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    char abs[512];
    snprintf(abs, sizeof(abs), "%s/%s", srv->sd_root, rel);
    if (mkdir_p(abs) < 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"mkdir_failed\"}");
        return;
    }
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_files_move(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[1024];
    read_body(fd, req, body, sizeof(body));
    char from[256], to[256];
    if (!json_find_str(body, "from", from, sizeof(from)) ||
        !json_find_str(body, "to", to, sizeof(to)) || !from[0] || !to[0]) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    fs_strip_slashes(from);
    fs_strip_slashes(to);
    if (path_guard(from) || path_guard(to) ||
        fs_is_protected(from) || fs_is_protected(to)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    char abs_from[512], abs_to[512];
    snprintf(abs_from, sizeof(abs_from), "%s/%s", srv->sd_root, from);
    snprintf(abs_to, sizeof(abs_to), "%s/%s", srv->sd_root, to);
    struct stat st;
    if (stat(abs_from, &st) < 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"not_found\"}");
        return;
    }
    if (stat(abs_to, &st) == 0) {
        send_json(fd, 409, "{\"ok\":false,\"error\":\"exists\"}");
        return;
    }
    size_t flen = strlen(from);
    if (!strncmp(to, from, flen) && to[flen] == '/') {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"subpath\"}");
        return;
    }
    char parent[512];
    snprintf(parent, sizeof(parent), "%s", abs_to);
    char *slash = strrchr(parent, '/');
    if (slash) *slash = '\0';
    else snprintf(parent, sizeof(parent), "%s", srv->sd_root);
    if (mkdir_p(parent) < 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"mkdir_failed\"}");
        return;
    }
    if (rename(abs_from, abs_to) < 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"move_failed\"}");
        return;
    }
    send_json(fd, 200, "{\"ok\":true}");
}

static void handle_files_delete(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char rel[256];
    if (!query_get(req, "path", rel, sizeof(rel))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    fs_strip_slashes(rel);
    if (!rel[0] || path_guard(rel) || fs_is_protected(rel)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    char pin[16];
    if (!query_get(req, "pin", pin, sizeof(pin)) || !pin[0])
        snprintf(pin, sizeof(pin), "%s", req->pin);
    if (!sd_verify_and_rotate_pin(srv, pin, fd)) return;
    char abs[512];
    snprintf(abs, sizeof(abs), "%s/%s", srv->sd_root, rel);
    if (rm_rf(abs) < 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"delete_failed\"}");
        return;
    }
    pthread_mutex_lock(&srv->lock);
    sd_get_space(srv->sd_root, &srv->st.sd_free, &srv->st.sd_total);
    srv->st.apps_count = count_apps(srv->sd_root);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    send_json(fd, 200, "{\"ok\":true}");
}

/* POST /api/files/delete - batch delete with PIN gate. */
static void handle_files_delete_batch(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[16384];
    read_body(fd, req, body, sizeof(body));
    char pin[16];
    if (!json_find_str(body, "pin", pin, sizeof(pin)) || !pin[0])
        snprintf(pin, sizeof(pin), "%s", req->pin);
    if (!sd_verify_and_rotate_pin(srv, pin, fd)) return;

    static char paths[128][256];
    int n = json_extract_str_array(body, "paths", paths, 128);
    if (n <= 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_paths\"}");
        return;
    }
    int deleted = 0, failed = 0;
    for (int i = 0; i < n; i++) {
        char rel[256];
        snprintf(rel, sizeof(rel), "%s", paths[i]);
        fs_strip_slashes(rel);
        if (!rel[0] || path_guard(rel) || fs_is_protected(rel)) {
            failed++;
            continue;
        }
        char abs[512];
        snprintf(abs, sizeof(abs), "%s/%s", srv->sd_root, rel);
        if (rm_rf(abs) < 0) failed++;
        else deleted++;
    }
    pthread_mutex_lock(&srv->lock);
    sd_get_space(srv->sd_root, &srv->st.sd_free, &srv->st.sd_total);
    srv->st.apps_count = count_apps(srv->sd_root);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    char out[96];
    snprintf(out, sizeof(out), "{\"ok\":true,\"deleted\":%d,\"failed\":%d}", deleted, failed);
    send_json(fd, 200, out);
}

/* POST /api/files/move-batch - move many paths into one destination dir. */
static void handle_files_move_batch(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[16384];
    read_body(fd, req, body, sizeof(body));
    char dest[256];
    if (!json_find_str(body, "dest", dest, sizeof(dest))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_dest\"}");
        return;
    }
    fs_strip_slashes(dest);
    if (dest[0] && (path_guard(dest) || fs_is_protected(dest))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_dest\"}");
        return;
    }
    char dest_abs[512];
    if (dest[0]) {
        snprintf(dest_abs, sizeof(dest_abs), "%s/%s", srv->sd_root, dest);
        if (mkdir_p(dest_abs) < 0) {
            send_json(fd, 400, "{\"ok\":false,\"error\":\"mkdir_failed\"}");
            return;
        }
    } else {
        snprintf(dest_abs, sizeof(dest_abs), "%s", srv->sd_root);
    }

    static char paths[128][256];
    int n = json_extract_str_array(body, "paths", paths, 128);
    if (n <= 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_paths\"}");
        return;
    }
    int moved = 0, failed = 0;
    for (int i = 0; i < n; i++) {
        char rel[256];
        snprintf(rel, sizeof(rel), "%s", paths[i]);
        fs_strip_slashes(rel);
        if (!rel[0] || path_guard(rel) || fs_is_protected(rel)) {
            failed++;
            continue;
        }
        const char *base = strrchr(rel, '/');
        base = base ? base + 1 : rel;
        char abs_from[512], abs_to[512];
        snprintf(abs_from, sizeof(abs_from), "%s/%s", srv->sd_root, rel);
        snprintf(abs_to, sizeof(abs_to), "%s/%s", dest_abs, base);
        if (rename(abs_from, abs_to) < 0) failed++;
        else moved++;
    }
    pthread_mutex_lock(&srv->lock);
    sd_get_space(srv->sd_root, &srv->st.sd_free, &srv->st.sd_total);
    srv->st.apps_count = count_apps(srv->sd_root);
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    char out[96];
    snprintf(out, sizeof(out), "{\"ok\":true,\"moved\":%d,\"failed\":%d}", moved, failed);
    send_json(fd, 200, out);
}

/* Progress context for ZIP download callback. */
typedef struct {
    sd_srv_t *srv;
    uint64_t last_update_ms;
    uint64_t last_bytes;
} dl_zip_prog_ctx_t;

static void dl_zip_prog_cb(void *ctx, uint64_t done, uint64_t total)
{
    dl_zip_prog_ctx_t *c = (dl_zip_prog_ctx_t *)ctx;
    sd_srv_t *srv = c->srv;
    
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    uint64_t now_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
    
    pthread_mutex_lock(&srv->lock);
    srv->st.bytes_done = done;
    srv->st.bytes_total = total;
    if (now_ms - c->last_update_ms >= 150) {
        uint64_t delta = done >= c->last_bytes ? (done - c->last_bytes) : 0;
        srv->st.speed_bps = delta * 1000 / (now_ms - c->last_update_ms);
        c->last_bytes = done;
        c->last_update_ms = now_ms;
    }
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
}

/* GET /api/files/download?path=<rel> - stream one regular file. */
static void handle_files_download(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char rel[256];
    if (!query_get(req, "path", rel, sizeof(rel))) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    fs_strip_slashes(rel);
    if (!rel[0] || path_guard(rel) || fs_is_protected(rel)) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_path\"}");
        return;
    }
    char abs[512];
    snprintf(abs, sizeof(abs), "%s/%s", srv->sd_root, rel);
    struct stat st;
    if (stat(abs, &st) < 0 || !S_ISREG(st.st_mode)) {
        send_json(fd, 404, "{\"ok\":false,\"error\":\"not_found\"}");
        return;
    }
    const char *base = strrchr(rel, '/');
    base = base ? base + 1 : rel;
    char fname[256];
    size_t o = 0;
    for (const char *c = base; *c && o + 1 < sizeof(fname); c++) {
        if (*c != '"' && *c != '\r' && *c != '\n') fname[o++] = *c;
    }
    fname[o] = '\0';
    char hdr[512];
    int n = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/octet-stream\r\n"
        "Content-Disposition: attachment; filename=\"%s\"\r\n"
        "Content-Length: %llu\r\n"
        "X-Total-Bytes: %llu\r\n"
        "Connection: close\r\n\r\n",
        fname, (unsigned long long)st.st_size, (unsigned long long)st.st_size);
    if (n > 0) write_all(fd, hdr, (size_t)n);
    
    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_DOWNLOADING;
    snprintf(srv->st.active_name, sizeof(srv->st.active_name), "%s", base);
    srv->st.bytes_done = 0;
    srv->st.bytes_total = st.st_size;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    
    int in = open(abs, O_RDONLY);
    if (in < 0) {
        pthread_mutex_lock(&srv->lock);
        srv->st.mode = SD_MODE_READY;
        srv->st.speed_bps = 0;
        srv->st.ui_gen++;
        pthread_mutex_unlock(&srv->lock);
        set_event(srv, "Download cancelled");
        return;
    }
    
    char buf[16384];
    ssize_t r;
    uint64_t bytes_done = 0;
    uint64_t last_update_ms = 0;
    uint64_t last_bytes = 0;
    int ok = 1;
    
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    last_update_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
    
    while ((r = read(in, buf, sizeof(buf))) > 0) {
        if (write_all(fd, buf, (size_t)r) < 0) {
            ok = 0;
            break;
        }
        bytes_done += (uint64_t)r;
        
        clock_gettime(CLOCK_MONOTONIC, &ts);
        uint64_t now_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
        if (now_ms - last_update_ms >= 150) {
            pthread_mutex_lock(&srv->lock);
            srv->st.bytes_done = bytes_done;
            uint64_t delta = bytes_done >= last_bytes ? (bytes_done - last_bytes) : 0;
            srv->st.speed_bps = delta * 1000 / (now_ms - last_update_ms);
            srv->st.ui_gen++;
            pthread_mutex_unlock(&srv->lock);
            last_bytes = bytes_done;
            last_update_ms = now_ms;
        }
    }
    close(in);
    
    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_READY;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    set_event(srv, ok ? "Sent file" : "Download cancelled");
}

/* POST /api/files/download-zip - stream selected paths as one ZIP. */
static void handle_files_download_zip(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[16384];
    read_body(fd, req, body, sizeof(body));
    static char paths[128][256];
    int n = json_extract_str_array(body, "paths", paths, 128);
    if (n <= 0) {
        send_json(fd, 400, "{\"ok\":false,\"error\":\"bad_paths\"}");
        return;
    }
    zip_entry_t *entries = calloc(512, sizeof(zip_entry_t));
    if (!entries) {
        send_json(fd, 500, "{\"ok\":false,\"error\":\"oom\"}");
        return;
    }
    int count = 0;
    uint64_t total = 0;
    int overflow = 0;
    for (int i = 0; i < n && !overflow; i++) {
        char rel[256];
        snprintf(rel, sizeof(rel), "%s", paths[i]);
        fs_strip_slashes(rel);
        if (!rel[0] || path_guard(rel) || fs_is_protected(rel)) continue;
        char abs[512];
        snprintf(abs, sizeof(abs), "%s/%s", srv->sd_root, rel);
        struct stat st;
        if (lstat(abs, &st) < 0) continue;
        if (S_ISREG(st.st_mode)) {
            const char *base = strrchr(rel, '/');
            base = base ? base + 1 : rel;
            if (count >= 512 || total + (uint64_t)st.st_size > 512u * 1024u * 1024u) {
                overflow = 1;
                break;
            }
            snprintf(entries[count].abs, sizeof(entries[count].abs), "%s", abs);
            snprintf(entries[count].zname, sizeof(entries[count].zname), "%s", base);
            entries[count].size = (uint32_t)st.st_size;
            entries[count].crc = 0;
            entries[count].local_off = 0;
            count++;
            total += (uint64_t)st.st_size;
        } else if (S_ISDIR(st.st_mode)) {
            const char *base = strrchr(rel, '/');
            base = base ? base + 1 : rel;
            zip_collect(srv->sd_root, rel, base, entries, &count, &total, &overflow);
        }
    }
    if (count == 0) {
        free(entries);
        send_json(fd, 400, "{\"ok\":false,\"error\":\"No files found in selection\"}");
        return;
    }
    
    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_DOWNLOADING;
    snprintf(srv->st.active_name, sizeof(srv->st.active_name), "snowdrop-files.zip");
    srv->st.bytes_done = 0;
    srv->st.bytes_total = total;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    
    dl_zip_prog_ctx_t prog_ctx = { .srv = srv, .last_update_ms = 0, .last_bytes = 0 };
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    prog_ctx.last_update_ms = (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000);
    
    int ok = zip_stream_response(fd, entries, count, dl_zip_prog_cb, &prog_ctx) == 0;
    free(entries);
    
    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_READY;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    set_event(srv, ok ? "Sent ZIP archive" : "Download cancelled");
}

static void handle_settings_get(sd_srv_t *srv, int fd)
{
    char body[320];
    pthread_mutex_lock(&srv->lock);
    settings_json(srv, body, sizeof(body));
    pthread_mutex_unlock(&srv->lock);
    send_json(fd, 200, body);
}

static int json_find_bool(const char *json, const char *key, int *out)
{
    char pat[32];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char *p = strstr(json, pat);
    if (!p) return 0;
    p = strchr(p + strlen(pat), ':');
    if (!p) return 0;
    p++;
    while (*p == ' ' || *p == '\t' || *p == '"') p++;
    if (strncmp(p, "true", 4) == 0 || *p == '1') { *out = 1; return 1; }
    if (strncmp(p, "false", 5) == 0 || *p == '0') { *out = 0; return 1; }
    return 0;
}

static void handle_settings_post(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[2048];
    read_body(fd, req, body, sizeof(body));

    char val[128];
    int bval = 0;
    pthread_mutex_lock(&srv->lock);
    if (json_find_str(body, "theme", val, sizeof(val)))
        srv->st.theme = !strcmp(val, "joy") ? SD_THEME_JOY : SD_THEME_GLACIER;
    if (json_find_str(body, "ui_style", val, sizeof(val)))
        srv->st.ui_style = !strcmp(val, "frost") ? SD_UI_FROST : SD_UI_CLASSIC;
    if (json_find_bool(body, "exp_register", &bval))
        srv->st.exp_register = bval;
    if (json_find_str(body, "update_repo", val, sizeof(val)) && val[0] &&
        strlen(val) < sizeof(srv->st.update_repo))
        snprintf(srv->st.update_repo, sizeof(srv->st.update_repo), "%s", val);
    settings_save(srv);
    srv->st.ui_gen++;
    settings_json(srv, body, sizeof(body));
    pthread_mutex_unlock(&srv->lock);
    send_json(fd, 200, body);
}

static void handle_self_update(sd_srv_t *srv, const http_req_t *req, int fd)
{
    if (req->content_length > SD_SELFUPDATE_MAX) {
        send_json(fd, 413, "{\"error\":\"too_large\"}");
        return;
    }
    uint64_t free_b, total_b;
    sd_get_space(srv->sd_root, &free_b, &total_b);
    if (free_b < req->content_length * 2 + SD_RESERVE) {
        send_json(fd, 507, "{\"error\":\"insufficient_storage\"}");
        return;
    }

    char tmpdir[300], tmp_zip[340];
    snprintf(tmpdir, sizeof(tmpdir), "%s/.snowdrop-tmp", srv->sd_root);
    snprintf(tmp_zip, sizeof(tmp_zip), "%s/selfupdate_%d.zip", tmpdir, (int)getpid());
    if (mkdir_p(tmpdir) < 0) {
        send_json(fd, 500, "{\"error\":\"mkdir_failed\"}");
        return;
    }
    int out = open(tmp_zip, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        send_json(fd, 500, "{\"error\":\"open_failed\"}");
        return;
    }

    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_UPLOADING;
    snprintf(srv->st.active_name, sizeof(srv->st.active_name), "snowdrop");
    srv->st.bytes_done = 0;
    srv->st.bytes_total = req->content_length;
    srv->st.speed_bps = 0;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);

    char buf[SD_IOBUF];
    uint64_t done = 0;
    int ok = 1;
    while (done < req->content_length) {
        size_t want = req->content_length - done;
        if (want > sizeof(buf)) want = sizeof(buf);
        ssize_t n = read(fd, buf, want);
        if (n <= 0) { ok = 0; break; }
        if (write_all(out, buf, (size_t)n) < 0) { ok = 0; break; }
        done += (uint64_t)n;
    }
    fsync(out);
    close(out);

    pthread_mutex_lock(&srv->lock);
    srv->st.mode = SD_MODE_EXTRACTING;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);

    /* Back up the previous binary outside apps/ before zip_install_applet replaces the folder. */
    char prev_stage[320];
    snprintf(prev_stage, sizeof(prev_stage), "%s/.snowdrop-prev", srv->sd_root);
    int had_prev = 0;
    {
        static const char *cand[2] = { "%s/apps/SnowDrop/snowdrop", "%s/apps/snowdrop/snowdrop" };
        for (int i = 0; i < 2 && !had_prev; i++) {
            char cur_bin[320];
            snprintf(cur_bin, sizeof(cur_bin), cand[i], srv->sd_root);
            int sfd = open(cur_bin, O_RDONLY);
            if (sfd >= 0) {
                int dfd = open(prev_stage, O_WRONLY | O_CREAT | O_TRUNC, 0755);
                if (dfd >= 0) {
                    ssize_t r;
                    while ((r = read(sfd, buf, sizeof(buf))) > 0) {
                        if (write_all(dfd, buf, (size_t)r) < 0) break;
                    }
                    fsync(dfd);
                    close(dfd);
                    had_prev = 1;
                }
                close(sfd);
            }
        }
    }

    zip_install_result_t res;
    memset(&res, 0, sizeof(res));
    if (ok)
        zip_install_applet(srv->sd_root, tmp_zip, 0,
                           srv->registry_path[0] ? srv->registry_path : NULL,
                           &res);
    unlink(tmp_zip);

    if (had_prev) {
        if (res.ok && res.install_path[0]) {
            char prev_dst[600];
            snprintf(prev_dst, sizeof(prev_dst), "%s/snowdrop.prev", res.install_path);
            if (rename(prev_stage, prev_dst) != 0) {
                /* Cross-device fallback: copy bytes then remove the staged file. */
                int sfd = open(prev_stage, O_RDONLY);
                int dfd = open(prev_dst, O_WRONLY | O_CREAT | O_TRUNC, 0755);
                if (sfd >= 0 && dfd >= 0) {
                    ssize_t r;
                    while ((r = read(sfd, buf, sizeof(buf))) > 0) {
                        if (write_all(dfd, buf, (size_t)r) < 0) break;
                    }
                    fsync(dfd);
                }
                if (dfd >= 0) close(dfd);
                if (sfd >= 0) close(sfd);
                unlink(prev_stage);
            }
        } else {
            unlink(prev_stage);
        }
    }

    if (os_is_diskos() && res.ok && res.install_path[0]) {
        /* Seamless self-update when SnowDrop was bootstrapped on diskOS NAND. */
        const char *dapps = os_get_diskos_apps_dir();
        char cur[600], newp[600], src[700];
        snprintf(cur, sizeof(cur), "%s/snowdrop/snowdrop", dapps);
        snprintf(newp, sizeof(newp), "%s/snowdrop/snowdrop.new", dapps);
        snprintf(src, sizeof(src), "%s/snowdrop", res.install_path);
        struct stat st;
        if (stat(cur, &st) == 0 && S_ISREG(st.st_mode)) {
            int sfd = open(src, O_RDONLY);
            int dfd = open(newp, O_WRONLY | O_CREAT | O_TRUNC, 0755);
            if (sfd >= 0 && dfd >= 0) {
                ssize_t r;
                int copy_ok = 1;
                while ((r = read(sfd, buf, sizeof(buf))) > 0) {
                    if (write_all(dfd, buf, (size_t)r) < 0) { copy_ok = 0; break; }
                }
                if (r < 0) copy_ok = 0;
                if (copy_ok)
                    fsync(dfd);
                close(dfd);
                close(sfd);
                if (copy_ok)
                    rename(newp, cur);
                else
                    unlink(newp);
            } else {
                if (dfd >= 0) close(dfd);
                if (sfd >= 0) close(sfd);
                unlink(newp);
            }
        }
    }

    pthread_mutex_lock(&srv->lock);
    srv->st.mode = res.ok ? SD_MODE_DONE : SD_MODE_ERROR;
    srv->st.ui_gen++;
    pthread_mutex_unlock(&srv->lock);
    set_event(srv, res.ok ? "Updated SnowDrop! Restart app" : "self-update failed");

    if (!res.ok) {
        char body[320], emsg[256];
        json_escape(emsg, sizeof(emsg), res.message);
        snprintf(body, sizeof(body), "{\"ok\":false,\"message\":\"%s\"}", emsg);
        send_json(fd, 400, body);
        return;
    }
    send_json(fd, 200,
        "{\"ok\":true,\"message\":\"Updated SnowDrop! Restart app to apply.\","
        "\"version\":\"" SNOWDROP_VERSION "\"}");
}

static void handle_auth(sd_srv_t *srv, const http_req_t *req, int fd)
{
    char body[256];
    size_t o = 0;
    char buf[SD_IOBUF];
    uint64_t remaining = req->content_length;
    while (o < sizeof(body) - 1 && remaining > 0) {
        size_t want = remaining;
        if (want > sizeof(buf)) want = sizeof(buf);
        ssize_t n = read(fd, buf, want);
        if (n <= 0) break;
        memcpy(body + o, buf, (size_t)n);
        o += (size_t)n;
        remaining -= (uint64_t)n;
    }
    body[o] = '\0';

    char pin[16];
    if (!json_find_str(body, "pin", pin, sizeof(pin)))
        snprintf(pin, sizeof(pin), "%s", req->pin);

    pthread_mutex_lock(&srv->lock);
    if (time(NULL) < srv->pin_lock_until) {
        pthread_mutex_unlock(&srv->lock);
        send_json(fd, 429,
            "{\"ok\":false,\"error\":\"Too many tries. Wait 3s and check new PIN.\"}");
        return;
    }
    if (check_pin(srv, pin)) {
        srv->pin_fails = 0;
        char tok[33];
        sd_issue_token_locked(srv, tok);
        sd_rotate_pin_locked(srv);
        pthread_mutex_unlock(&srv->lock);
        char out[96];
        snprintf(out, sizeof(out), "{\"ok\":true,\"token\":\"%s\"}", tok);
        send_json(fd, 200, out);
        return;
    }
    srv->pin_fails++;
    if (srv->pin_fails >= 5) {
        srv->pin_lock_until = time(NULL) + 3;
        srv->pin_fails = 0;
        sd_rotate_pin_locked(srv);
        pthread_mutex_unlock(&srv->lock);
        send_json(fd, 429,
            "{\"ok\":false,\"error\":\"Too many tries. Wait 3s and check new PIN.\"}");
        return;
    }
    pthread_mutex_unlock(&srv->lock);
    send_json(fd, 401, "{\"ok\":false,\"error\":\"Invalid PIN\"}");
}

static void handle_client(sd_srv_t *srv, int fd)
{
    http_req_t req;
    if (parse_request(fd, &req) < 0) return;

    if (strncmp(req.path, "/api/", 5) == 0 && strcmp(req.path, "/api/auth") != 0) {
        if (!sd_token_valid(srv, req.token)) {
            drain_body(fd, req.content_length);
            send_json(fd, 401, "{\"ok\":false,\"error\":\"Pairing required\"}");
            return;
        }
    }

    if (!strcmp(req.method, "GET") &&
        (!strcmp(req.path, "/") || !strcmp(req.path, "/index.html"))) {
        handle_index(fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/status")) {
        handle_status(srv, fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/catalog")) {
        handle_catalog(fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/apps")) {
        handle_apps(srv, fd);
    } else if (!strcmp(req.method, "DELETE") && !strcmp(req.path, "/api/apps")) {
        handle_delete_app(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/install-zip")) {
        handle_install_zip(srv, &req, fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/settings")) {
        handle_settings_get(srv, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/settings")) {
        handle_settings_post(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/self-update")) {
        handle_self_update(srv, &req, fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/dirs")) {
        handle_dirs(srv, fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/files")) {
        handle_files(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/upload")) {
        handle_upload(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/files/mkdir")) {
        handle_files_mkdir(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/files/move")) {
        handle_files_move(srv, &req, fd);
    } else if (!strcmp(req.method, "DELETE") && !strcmp(req.path, "/api/files")) {
        handle_files_delete(srv, &req, fd);
    } else if (!strcmp(req.method, "GET") && !strcmp(req.path, "/api/files/download")) {
        handle_files_download(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/files/download-zip")) {
        handle_files_download_zip(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/files/delete")) {
        handle_files_delete_batch(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/files/move-batch")) {
        handle_files_move_batch(srv, &req, fd);
    } else if (!strcmp(req.method, "POST") && !strcmp(req.path, "/api/auth")) {
        handle_auth(srv, &req, fd);
    } else {
        send_json(fd, 404, "{\"error\":\"not_found\"}");
    }
}

int sd_srv_run(sd_srv_t *srv)
{
    signal(SIGPIPE, SIG_IGN);
    while (!srv->stop_flag) {
        struct sockaddr_in cli;
        socklen_t cl = sizeof(cli);
        int cfd = accept(srv->listen_fd, (struct sockaddr *)&cli, &cl);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            if (srv->stop_flag) break;
            continue;
        }
        int one = 1;
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));
        int rcvbuf = 64 * 1024;
        setsockopt(cfd, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));
        struct timeval tv = { .tv_sec = 30, .tv_usec = 0 };
        setsockopt(cfd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(cfd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        handle_client(srv, cfd);
        close(cfd);
    }
    return 0;
}