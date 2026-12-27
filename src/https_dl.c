/*
 * https_dl.c - tiny, zero-dependency-link native HTTPS downloader.
 *
 * Loads libssl dynamically via dlopen (libssl.so.1.1, libssl.so.3, libssl.so)
 * so the binary links against nothing but libc/libdl. OpenSSL types are kept
 * opaque (typedef void) so we never include <openssl/ssl.h>.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "https_dl.h"

#include <ctype.h>
#include <dlfcn.h>
#include <netdb.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

/* Opaque OpenSSL types - never include openssl headers. */
typedef void SSL_CTX;
typedef void SSL;
typedef void SSL_METHOD;

/* Resolved libssl function pointers. */
static struct {
    void *lib;
    SSL_METHOD *(*tls_client_method)(void);
    SSL_CTX *(*ctx_new)(const SSL_METHOD *);
    void (*ctx_free)(SSL_CTX *);
    SSL *(*ssl_new)(SSL_CTX *);
    void (*ssl_free)(SSL *);
    int (*ssl_set_fd)(SSL *, int);
    int (*ssl_connect)(SSL *);
    int (*ssl_read)(SSL *, void *, int);
    int (*ssl_write)(SSL *, const void *, int);
    int (*ssl_shutdown)(SSL *);
    long (*ssl_ctrl)(SSL *, int, long, void *);
} S;

#define SSL_CTRL_SET_TLSEXT_HOSTNAME 55
#define TLSEXT_NAMETYPE_host_name    0

static void set_err(char *err_out, size_t err_cap, const char *msg)
{
    if (err_out && err_cap > 0)
        snprintf(err_out, err_cap, "%s", msg);
}

/* Load libssl (and libcrypto with RTLD_GLOBAL first) exactly once. */
static int load_ssl(void)
{
    if (S.lib)
        return 0;

    /* Preload libcrypto globally so libssl's undefined symbols resolve
     * cleanly on MIPS glibc. */
    const char *cryptos[] = { "libcrypto.so.1.1", "libcrypto.so.3", NULL };
    for (int i = 0; cryptos[i]; i++) {
        void *h = dlopen(cryptos[i], RTLD_LAZY | RTLD_GLOBAL);
        if (h)
            break; /* keep it loaded */
    }

    const char *libs[] = { "libssl.so.1.1", "libssl.so.3", "libssl.so", NULL };
    for (int i = 0; libs[i]; i++) {
        void *h = dlopen(libs[i], RTLD_LAZY | RTLD_LOCAL);
        if (!h)
            continue;
        S.lib = h;
        break;
    }
    if (!S.lib)
        return -1;

    S.tls_client_method = (SSL_METHOD *(*)(void))dlsym(S.lib, "TLS_client_method");
    if (!S.tls_client_method)
        S.tls_client_method = (SSL_METHOD *(*)(void))dlsym(S.lib, "SSLv23_client_method");
    S.ctx_new      = (SSL_CTX *(*)(const SSL_METHOD *))dlsym(S.lib, "SSL_CTX_new");
    S.ctx_free     = (void (*)(SSL_CTX *))dlsym(S.lib, "SSL_CTX_free");
    S.ssl_new      = (SSL *(*)(SSL_CTX *))dlsym(S.lib, "SSL_new");
    S.ssl_free     = (void (*)(SSL *))dlsym(S.lib, "SSL_free");
    S.ssl_set_fd   = (int (*)(SSL *, int))dlsym(S.lib, "SSL_set_fd");
    S.ssl_connect  = (int (*)(SSL *))dlsym(S.lib, "SSL_connect");
    S.ssl_read     = (int (*)(SSL *, void *, int))dlsym(S.lib, "SSL_read");
    S.ssl_write    = (int (*)(SSL *, const void *, int))dlsym(S.lib, "SSL_write");
    S.ssl_shutdown = (int (*)(SSL *))dlsym(S.lib, "SSL_shutdown");
    S.ssl_ctrl     = (long (*)(SSL *, int, long, void *))dlsym(S.lib, "SSL_ctrl");

    if (!S.tls_client_method || !S.ctx_new || !S.ctx_free || !S.ssl_new ||
        !S.ssl_free || !S.ssl_set_fd || !S.ssl_connect || !S.ssl_read ||
        !S.ssl_write || !S.ssl_shutdown || !S.ssl_ctrl) {
        dlclose(S.lib);
        S.lib = NULL;
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* URL parsing                                                         */
/* ------------------------------------------------------------------ */

typedef struct {
    char host[256];
    char path[2048];
    int port;
    int is_tls;
} parsed_url_t;

static int parse_url(const char *url, parsed_url_t *u)
{
    const char *p = url;
    if (strncmp(p, "https://", 8) == 0) {
        u->is_tls = 1;
        u->port = 443;
        p += 8;
    } else if (strncmp(p, "http://", 7) == 0) {
        u->is_tls = 0;
        u->port = 80;
        p += 7;
    } else {
        return -1;
    }

    const char *host_start = p;
    const char *path_start = NULL;
    const char *q;
    for (q = p; *q && *q != '/'; q++) {
        if (*q == ':')
            path_start = q; /* port separator candidate */
    }
    if (!path_start)
        path_start = q;

    const char *colon = strchr(host_start, ':');
    size_t hlen;
    if (colon && colon < path_start) {
        hlen = (size_t)(colon - host_start);
        u->port = atoi(colon + 1);
        if (u->port <= 0 || u->port > 65535)
            u->port = u->is_tls ? 443 : 80;
    } else {
        hlen = (size_t)(path_start - host_start);
    }
    if (hlen == 0 || hlen >= sizeof(u->host))
        return -1;
    memcpy(u->host, host_start, hlen);
    u->host[hlen] = '\0';

    if (*path_start) {
        size_t plen = strlen(path_start);
        if (plen >= sizeof(u->path))
            plen = sizeof(u->path) - 1;
        memcpy(u->path, path_start, plen);
        u->path[plen] = '\0';
    } else {
        u->path[0] = '/';
        u->path[1] = '\0';
    }
    return 0;
}

/* Resolve Location header against current URL (absolute or relative). */
static int resolve_location(const char *loc, const parsed_url_t *cur,
                            parsed_url_t *out)
{
    while (*loc == ' ' || *loc == '\t')
        loc++;
    if (strncmp(loc, "https://", 8) == 0 || strncmp(loc, "http://", 7) == 0)
        return parse_url(loc, out);

    char abs[2304];
    if (loc[0] != '/')
        snprintf(abs, sizeof(abs), "%s://%s:%d/%s",
                 cur->is_tls ? "https" : "http", cur->host, cur->port, loc);
    else
        snprintf(abs, sizeof(abs), "%s://%s:%d%s",
                 cur->is_tls ? "https" : "http", cur->host, cur->port, loc);
    return parse_url(abs, out);
}

/* ------------------------------------------------------------------ */
/* Socket / TLS helpers                                                */
/* ------------------------------------------------------------------ */

static int tcp_connect(const parsed_url_t *u)
{
    char portstr[16];
    snprintf(portstr, sizeof(portstr), "%d", u->port);

    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    struct addrinfo *res = NULL;
    if (getaddrinfo(u->host, portstr, &hints, &res) != 0 || !res)
        return -1;

    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0)
            continue;
        struct timeval tv;
        tv.tv_sec = 20;
        tv.tv_usec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, ai->ai_addr, ai->ai_addrlen) == 0)
            break;
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int tls_write_all(SSL *ssl, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        int n = S.ssl_write(ssl, buf + off, (int)(len - off));
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

static int plain_write_all(int fd, const char *buf, size_t len)
{
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, buf + off, len - off);
        if (n <= 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

/* Read until "\r\n\r\n" found (header buffer cap). Body bytes already read
 * past the delimiter are copied into body/body_cap. Returns header length
 * (including delimiter) or -1. */
static int read_headers(int fd, SSL *ssl, char *buf, size_t cap,
                        char *body, size_t body_cap, size_t *body_len)
{
    (void)body;
    (void)body_cap;
    size_t total = 0;
    *body_len = 0;
    while (total + 1 < cap) {
        int n = ssl ? S.ssl_read(ssl, buf + total, 1) : (int)read(fd, buf + total, 1);
        if (n <= 0)
            return -1;
        total += (size_t)n;
        if (total >= 4 &&
            buf[total - 4] == '\r' && buf[total - 3] == '\n' &&
            buf[total - 2] == '\r' && buf[total - 1] == '\n') {
            buf[total] = '\0';
            return (int)total;
        }
    }
    return -1;
}

/* Case-insensitive header value lookup in the header block. */
static int find_header(const char *hdrs, size_t hlen, const char *name,
                       char *out, size_t out_cap)
{
    size_t nlen = strlen(name);
    size_t i = 0;
    while (i < hlen) {
        if (i + nlen < hlen) {
            int match = 1;
            for (size_t j = 0; j < nlen; j++) {
                char a = (char)tolower((unsigned char)hdrs[i + j]);
                char b = (char)tolower((unsigned char)name[j]);
                if (a != b) { match = 0; break; }
            }
            if (match && hdrs[i + nlen] == ':') {
                const char *v = hdrs + i + nlen + 1;
                const char *vend = v;
                while (vend < hdrs + hlen && *vend != '\r' && *vend != '\n')
                    vend++;
                while (v < vend && (*v == ' ' || *v == '\t'))
                    v++;
                size_t vlen = (size_t)(vend - v);
                if (vlen >= out_cap)
                    vlen = out_cap - 1;
                memcpy(out, v, vlen);
                out[vlen] = '\0';
                return 0;
            }
        }
        while (i < hlen && hdrs[i] != '\n')
            i++;
        i++;
    }
    return -1;
}
/* ------------------------------------------------------------------ */
/* Body streaming                                                      */
/* ------------------------------------------------------------------ */

static int read_more(int fd, SSL *ssl, char *buf, int want)
{
    if (ssl)
        return S.ssl_read(ssl, buf, want);
    return (int)read(fd, buf, (size_t)want);
}

static int stream_plain(int fd, SSL *ssl, FILE *f, long long content_len,
                        https_prog_cb_t cb, void *cb_ctx)
{
    char buf[16384];
    long long remaining = content_len;
    uint64_t done = 0;
    uint64_t total = content_len > 0 ? (uint64_t)content_len : 0;
    if (cb)
        cb(done, total, cb_ctx);
    for (;;) {
        int want = 16384;
        if (content_len >= 0 && remaining > 0 && remaining < want)
            want = (int)remaining;
        int n = read_more(fd, ssl, buf, want);
        if (n < 0)
            return -1;
        if (n == 0)
            break; /* EOF */
        if (fwrite(buf, 1, (size_t)n, f) != (size_t)n)
            return -1;
        done += (uint64_t)n;
        if (cb && (done % 32768 < (uint64_t)n || done == total))
            cb(done, total, cb_ctx);
        if (content_len >= 0) {
            remaining -= n;
            if (remaining <= 0)
                break;
        }
    }
    if (cb)
        cb(done, total, cb_ctx);
    return 0;
}

static int stream_chunked(int fd, SSL *ssl, FILE *f,
                          https_prog_cb_t cb, void *cb_ctx)
{
    char line[512];
    uint64_t done = 0;
    if (cb)
        cb(done, 0, cb_ctx);
    for (;;) {
        /* Read chunk-size line */
        size_t lp = 0;
        for (;;) {
            if (lp >= sizeof(line) - 1)
                return -1;
            int c = read_more(fd, ssl, line + lp, 1);
            if (c <= 0)
                return -1;
            if (line[lp] == '\n') {
                line[lp] = '\0';
                lp++;
                break;
            }
            lp++;
        }
        size_t ll = strlen(line);
        if (ll && line[ll - 1] == '\r')
            line[ll - 1] = '\0';
        unsigned long long sz = strtoull(line, NULL, 16);
        if (sz == 0)
            break; /* terminating chunk */

        unsigned long long got = 0;
        char chunk_buf[4096];
        while (got < sz) {
            int want = (int)(sz - got);
            if (want > (int)sizeof(chunk_buf))
                want = (int)sizeof(chunk_buf);
            int n = read_more(fd, ssl, chunk_buf, want);
            if (n <= 0)
                return -1;
            if (fwrite(chunk_buf, 1, (size_t)n, f) != (size_t)n)
                return -1;
            got += (unsigned long long)n;
            done += (uint64_t)n;
            if (cb && (done % 32768 < (uint64_t)n))
                cb(done, 0, cb_ctx);
        }
        char crlf[2];
        int n = read_more(fd, ssl, crlf, 1);
        if (n <= 0 || crlf[0] != '\r')
            return -1;
        n = read_more(fd, ssl, crlf, 1);
        if (n <= 0 || crlf[0] != '\n')
            return -1;
    }
    if (cb)
        cb(done, 0, cb_ctx);
    return 0;
}

/* ------------------------------------------------------------------ */
/* One request/response cycle                                          */
/* ------------------------------------------------------------------ */

/* Returns:  0 = body streamed to out_path
 *          -1 = hard error (reason in err_out)
 *          -2 = redirect (new URL in redir) */
static int do_request(const parsed_url_t *u, const char *out_path,
                      parsed_url_t *redir, https_prog_cb_t cb, void *cb_ctx,
                      char *err_out, size_t err_cap)
{
    int fd = tcp_connect(u);
    if (fd < 0) {
        set_err(err_out, err_cap, "DNS failed");
        return -1;
    }

    SSL *ssl = NULL;
    SSL_CTX *ctx = NULL;
    if (u->is_tls) {
        const SSL_METHOD *m = S.tls_client_method();
        ctx = S.ctx_new(m);
        if (!ctx) {
            close(fd);
            set_err(err_out, err_cap, "TLS ctx failed");
            return -1;
        }
        ssl = S.ssl_new(ctx);
        if (!ssl) {
            S.ctx_free(ctx);
            close(fd);
            set_err(err_out, err_cap, "TLS new failed");
            return -1;
        }
        if (S.ssl_set_fd(ssl, fd) != 1) {
            S.ssl_free(ssl);
            S.ctx_free(ctx);
            close(fd);
            set_err(err_out, err_cap, "TLS set_fd failed");
            return -1;
        }
        /* SNI - mandatory for GitHub & Cloudflare */
        if (S.ssl_ctrl(ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME,
                       TLSEXT_NAMETYPE_host_name, (char *)u->host) != 1) {
            S.ssl_free(ssl);
            S.ctx_free(ctx);
            close(fd);
            set_err(err_out, err_cap, "TLS SNI failed");
            return -1;
        }
        if (S.ssl_connect(ssl) != 1) {
            S.ssl_free(ssl);
            S.ctx_free(ctx);
            close(fd);
            set_err(err_out, err_cap, "TLS handshake failed");
            return -1;
        }
    }

    /* Build request */
    char req[2560];
    int rn = snprintf(req, sizeof(req),
                      "GET %s HTTP/1.1\r\n"
                      "Host: %s\r\n"
                      "User-Agent: SnowDrop/0.1.0\r\n"
                      "Accept: */*\r\n"
                      "Connection: close\r\n"
                      "\r\n",
                      u->path, u->host);
    if (rn <= 0 || (size_t)rn >= sizeof(req)) {
        if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
        close(fd);
        set_err(err_out, err_cap, "URL too long");
        return -1;
    }
    if (ssl ? tls_write_all(ssl, req, (size_t)rn)
            : plain_write_all(fd, req, (size_t)rn) != 0) {
        if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
        close(fd);
        set_err(err_out, err_cap, "Send failed");
        return -1;
    }

    /* Read headers (16 KB buffer) */
    char hdrs[16384];
    char body[8192];
    size_t body_len = 0;
    int hlen = read_headers(fd, ssl, hdrs, sizeof(hdrs), body, sizeof(body), &body_len);
    if (hlen < 0) {
        if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
        close(fd);
        set_err(err_out, err_cap, "Read failed");
        return -1;
    }

    /* Parse status code */
    if (strncmp(hdrs, "HTTP/", 5) != 0) {
        if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
        close(fd);
        set_err(err_out, err_cap, "Bad HTTP response");
        return -1;
    }
    int code = 0;
    {
        const char *sp = strchr(hdrs, ' ');
        if (!sp) {
            if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
            close(fd);
            set_err(err_out, err_cap, "Bad HTTP response");
            return -1;
        }
        code = atoi(sp + 1);
    }

    if (code == 301 || code == 302 || code == 303 || code == 307 || code == 308) {
        char loc[2048];
        if (find_header(hdrs, (size_t)hlen, "Location", loc, sizeof(loc)) == 0 &&
            resolve_location(loc, u, redir) == 0) {
            if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
            close(fd);
            return -2;
        }
    }

    if (code != 200) {
        if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
        close(fd);
        snprintf(err_out, err_cap, "HTTP %d", code);
        return -1;
    }

    /* Open output file */
    FILE *f = fopen(out_path, "wb");
    if (!f) {
        if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
        close(fd);
        set_err(err_out, err_cap, "Write failed");
        return -1;
    }

    int rc = 0;
    {
        char v[128];
        if (find_header(hdrs, (size_t)hlen, "Transfer-Encoding", v, sizeof(v)) == 0 &&
            strcasestr(v, "chunked") != NULL) {
            rc = stream_chunked(fd, ssl, f, cb, cb_ctx);
        } else {
            long long clen = -1;
            if (find_header(hdrs, (size_t)hlen, "Content-Length", v, sizeof(v)) == 0)
                clen = strtoll(v, NULL, 10);
            rc = stream_plain(fd, ssl, f, clen, cb, cb_ctx);
        }
    }
    fclose(f);

    if (ssl) { S.ssl_shutdown(ssl); S.ssl_free(ssl); S.ctx_free(ctx); }
    close(fd);

    if (rc != 0) {
        unlink(out_path);
        set_err(err_out, err_cap, "Write failed");
        return -1;
    }

    struct stat st;
    if (stat(out_path, &st) != 0 || st.st_size <= 0) {
        unlink(out_path);
        set_err(err_out, err_cap, "Empty response");
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Public API                                                          */
/* ------------------------------------------------------------------ */

int https_download(const char *url, const char *out_path, char *err_out, size_t err_cap)
{
    return https_download_ex(url, out_path, NULL, NULL, err_out, err_cap);
}

int https_download_ex(const char *url, const char *out_path, https_prog_cb_t cb, void *ctx, char *err_out, size_t err_cap)
{
    if (!url || !out_path) {
        set_err(err_out, err_cap, "Bad args");
        return -1;
    }
    if (load_ssl() != 0) {
        set_err(err_out, err_cap, "No libssl");
        return -1;
    }

    parsed_url_t cur;
    if (parse_url(url, &cur) != 0) {
        set_err(err_out, err_cap, "Bad URL");
        return -1;
    }

    for (int redirects = 0; redirects <= 6; redirects++) {
        parsed_url_t next;
        int rc = do_request(&cur, out_path, &next, cb, ctx, err_out, err_cap);
        if (rc == 0)
            return 0;
        if (rc == -2) {
            cur = next;
            continue;
        }
        return -1;
    }
    set_err(err_out, err_cap, "Too many redirects");
    return -1;
}