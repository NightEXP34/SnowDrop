#ifndef HTTPS_DL_H
#define HTTPS_DL_H

#include <stddef.h>
#include <stdint.h>

/*
 * Tiny zero-dependency-link HTTPS downloader.
 * Loads libssl dynamically at runtime (libssl.so.1.1 / libssl.so.3 / libssl.so).
 * Returns 0 on success (file written with > 0 bytes), non-zero on failure
 * with a concise human-readable reason in err_out.
 */
typedef void (*https_prog_cb_t)(uint64_t done, uint64_t total, void *ctx);

int https_download(const char *url, const char *out_path, char *err_out, size_t err_cap);
int https_download_ex(const char *url, const char *out_path, https_prog_cb_t cb, void *ctx, char *err_out, size_t err_cap);

#endif /* HTTPS_DL_H */