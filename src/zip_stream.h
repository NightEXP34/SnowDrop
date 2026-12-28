/* SPDX-License-Identifier: MIT */
#ifndef SNOWDROP_ZIP_STREAM_H
#define SNOWDROP_ZIP_STREAM_H

#include <stddef.h>
#include <stdint.h>

/* One file collected for the streaming ZIP response. */
typedef struct {
    char abs[512];      /* absolute path on the SD card */
    char zname[256];    /* entry name inside the zip */
    uint32_t crc;       /* filled while streaming */
    uint32_t size;      /* uncompressed size */
    uint32_t local_off; /* offset of the local file header */
} zip_entry_t;

/* Progress callback: called after each chunk with bytes written so far. */
typedef void (*zip_prog_cb_t)(void *ctx, uint64_t done, uint64_t total);

/* IEEE CRC32 (polynomial 0xEDB88320) over a buffer. */
uint32_t zip_crc32(uint32_t crc, const unsigned char *buf, size_t len);

/* Recursively collects regular files under <sd_root>/<rel> into entries.
 * Stops at 512 files or 512 MB total and sets *overflow when truncated.
 * Skips symlinks (lstat) and .snowdrop* entries. */
void zip_collect(const char *sd_root, const char *rel, const char *zname,
                 zip_entry_t *entries, int *count, uint64_t *total, int *overflow);

/* Streams entries as an uncompressed ZIP (Store, method 0) over HTTP with
 * exact Content-Length. Writes headers, local file headers with data
 * descriptors, the central directory and the EOCD. Returns 0 on success. */
int zip_stream_response(int fd, zip_entry_t *entries, int count, zip_prog_cb_t on_prog, void *ctx);

#endif /* SNOWDROP_ZIP_STREAM_H */