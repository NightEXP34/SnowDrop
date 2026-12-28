/* SPDX-License-Identifier: MIT */
#include "zip_stream.h"

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

uint32_t zip_crc32(uint32_t crc, const unsigned char *buf, size_t len)
{
    static uint32_t table[256];
    static int built = 0;
    if (!built) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++)
                c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            table[i] = c;
        }
        built = 1;
    }
    crc = ~crc;
    for (size_t i = 0; i < len; i++)
        crc = table[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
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

static int raw_write(int fd, const void *data, size_t len, uint64_t *zip_off)
{
    if (write_all(fd, data, len) < 0) return -1;
    *zip_off += len;
    return 0;
}

void zip_collect(const char *sd_root, const char *rel, const char *zname,
                 zip_entry_t *entries, int *count, uint64_t *total, int *overflow)
{
    if (*count >= 512 || *total > 512u * 1024u * 1024u) {
        *overflow = 1;
        return;
    }
    char abs[512];
    snprintf(abs, sizeof(abs), "%s/%s", sd_root, rel);
    struct stat st;
    if (lstat(abs, &st) < 0) return;
    if (S_ISREG(st.st_mode)) {
        if (*count >= 512 || *total + (uint64_t)st.st_size > 512u * 1024u * 1024u) {
            *overflow = 1;
            return;
        }
        snprintf(entries[*count].abs, sizeof(entries[*count].abs), "%s", abs);
        snprintf(entries[*count].zname, sizeof(entries[*count].zname), "%s", zname);
        entries[*count].size = (uint32_t)st.st_size;
        entries[*count].crc = 0;
        entries[*count].local_off = 0;
        (*count)++;
        *total += (uint64_t)st.st_size;
        return;
    }
    if (!S_ISDIR(st.st_mode)) return;
    DIR *d = opendir(abs);
    if (!d) return;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (!strncmp(e->d_name, ".snowdrop", 9)) continue;
        char child[512], czname[512];
        snprintf(child, sizeof(child), "%s/%s", rel, e->d_name);
        snprintf(czname, sizeof(czname), "%s/%s", zname, e->d_name);
        zip_collect(sd_root, child, czname, entries, count, total, overflow);
        if (*overflow) break;
    }
    closedir(d);
}

int zip_stream_response(int fd, zip_entry_t *entries, int count, zip_prog_cb_t on_prog, void *ctx)
{
    /* Compute exact uncompressed ZIP Store total size upfront. */
    uint64_t total_zip = 22; /* EOCD */
    for (int i = 0; i < count; i++) {
        uint32_t nl = (uint32_t)strlen(entries[i].zname);
        total_zip += 30u + nl + (uint64_t)entries[i].size + 16u + 46u + nl;
    }

    char hdr[512];
    int hn = snprintf(hdr, sizeof(hdr),
        "HTTP/1.1 200 OK\r\n"
        "Content-Type: application/zip\r\n"
        "Content-Disposition: attachment; filename=\"snowdrop-files.zip\"\r\n"
        "Content-Length: %llu\r\n"
        "X-Total-Bytes: %llu\r\n"
        "Connection: close\r\n"
        "\r\n",
        (unsigned long long)total_zip, (unsigned long long)total_zip);
    if (hn < 0) return -1;
    if (write_all(fd, hdr, (size_t)hn) < 0) return -1;

    uint64_t zip_off = 0;
    char buf[16384];
    for (int i = 0; i < count; i++) {
        uint32_t local_off = (uint32_t)zip_off;
        uint16_t name_len = (uint16_t)strlen(entries[i].zname);
        unsigned char lfh[30];
        memset(lfh, 0, sizeof(lfh));
        lfh[0] = 'P'; lfh[1] = 'K'; lfh[2] = 3; lfh[3] = 4;
        lfh[4] = 20; lfh[5] = 0; lfh[6] = 8; lfh[7] = 0;
        lfh[8] = 0; lfh[9] = 0;
        lfh[10] = 0; lfh[11] = 0; lfh[12] = 0; lfh[13] = 0;
        lfh[14] = 0; lfh[15] = 0; lfh[16] = 0; lfh[17] = 0;
        lfh[18] = 0; lfh[19] = 0; lfh[20] = 0; lfh[21] = 0;
        lfh[22] = 0; lfh[23] = 0; lfh[24] = 0; lfh[25] = 0;
        lfh[26] = (unsigned char)name_len; lfh[27] = (unsigned char)(name_len >> 8);
        lfh[28] = 0; lfh[29] = 0;
        if (raw_write(fd, lfh, 30, &zip_off) < 0) return -1;
        if (raw_write(fd, entries[i].zname, name_len, &zip_off) < 0) return -1;
        entries[i].local_off = local_off;

        int in = open(entries[i].abs, O_RDONLY);
        if (in < 0) return -1;
        uint32_t crc = 0;
        uint32_t actual = 0;
        ssize_t r;
        while ((r = read(in, buf, sizeof(buf))) > 0) {
            /* Read at most entries[i].size - actual bytes so byte count never exceeds declared Content-Length. */
            uint32_t remaining = entries[i].size - actual;
            if ((uint32_t)r > remaining) r = (ssize_t)remaining;
            crc = zip_crc32(crc, (const unsigned char *)buf, (size_t)r);
            if (raw_write(fd, buf, (size_t)r, &zip_off) < 0) {
                close(in);
                return -1;
            }
            actual += (uint32_t)r;
            if (on_prog) on_prog(ctx, zip_off, total_zip);
        }
        close(in);
        entries[i].crc = crc;
        entries[i].size = actual;

        unsigned char dd[16];
        dd[0] = 'P'; dd[1] = 'K'; dd[2] = 7; dd[3] = 8;
        dd[4] = (unsigned char)crc; dd[5] = (unsigned char)(crc >> 8);
        dd[6] = (unsigned char)(crc >> 16); dd[7] = (unsigned char)(crc >> 24);
        dd[8] = (unsigned char)actual; dd[9] = (unsigned char)(actual >> 8);
        dd[10] = (unsigned char)(actual >> 16); dd[11] = (unsigned char)(actual >> 24);
        dd[12] = dd[8]; dd[13] = dd[9]; dd[14] = dd[10]; dd[15] = dd[11];
        if (raw_write(fd, dd, 16, &zip_off) < 0) return -1;
    }

    uint64_t cd_off = zip_off;
    for (int i = 0; i < count; i++) {
        uint16_t name_len = (uint16_t)strlen(entries[i].zname);
        unsigned char cdh[46];
        memset(cdh, 0, sizeof(cdh));
        cdh[0] = 'P'; cdh[1] = 'K'; cdh[2] = 1; cdh[3] = 2;
        cdh[4] = 20; cdh[5] = 0; cdh[6] = 20; cdh[7] = 0;
        cdh[8] = 8; cdh[9] = 0; cdh[10] = 0; cdh[11] = 0;
        cdh[12] = 0; cdh[13] = 0; cdh[14] = 0; cdh[15] = 0;
        cdh[16] = (unsigned char)entries[i].crc; cdh[17] = (unsigned char)(entries[i].crc >> 8);
        cdh[18] = (unsigned char)(entries[i].crc >> 16); cdh[19] = (unsigned char)(entries[i].crc >> 24);
        cdh[20] = (unsigned char)entries[i].size; cdh[21] = (unsigned char)(entries[i].size >> 8);
        cdh[22] = (unsigned char)(entries[i].size >> 16); cdh[23] = (unsigned char)(entries[i].size >> 24);
        cdh[24] = (unsigned char)entries[i].size; cdh[25] = (unsigned char)(entries[i].size >> 8);
        cdh[26] = (unsigned char)(entries[i].size >> 16); cdh[27] = (unsigned char)(entries[i].size >> 24);
        cdh[28] = (unsigned char)name_len; cdh[29] = (unsigned char)(name_len >> 8);
        cdh[30] = 0; cdh[31] = 0; cdh[32] = 0; cdh[33] = 0;
        cdh[34] = 0; cdh[35] = 0; cdh[36] = 0; cdh[37] = 0;
        cdh[38] = 0; cdh[39] = 0; cdh[40] = 0; cdh[41] = 0;
        cdh[42] = (unsigned char)entries[i].local_off; cdh[43] = (unsigned char)(entries[i].local_off >> 8);
        cdh[44] = (unsigned char)(entries[i].local_off >> 16); cdh[45] = (unsigned char)(entries[i].local_off >> 24);
        if (raw_write(fd, cdh, 46, &zip_off) < 0) return -1;
        if (raw_write(fd, entries[i].zname, name_len, &zip_off) < 0) return -1;
    }
    uint32_t cd_size = (uint32_t)(zip_off - cd_off);
    unsigned char eocd[22];
    eocd[0] = 'P'; eocd[1] = 'K'; eocd[2] = 5; eocd[3] = 6;
    eocd[4] = 0; eocd[5] = 0; eocd[6] = 0; eocd[7] = 0;
    eocd[8] = (unsigned char)count; eocd[9] = (unsigned char)(count >> 8);
    eocd[10] = (unsigned char)count; eocd[11] = (unsigned char)(count >> 8);
    eocd[12] = (unsigned char)cd_size; eocd[13] = (unsigned char)(cd_size >> 8);
    eocd[14] = (unsigned char)(cd_size >> 16); eocd[15] = (unsigned char)(cd_size >> 24);
    eocd[16] = (unsigned char)cd_off; eocd[17] = (unsigned char)(cd_off >> 8);
    eocd[18] = (unsigned char)(cd_off >> 16); eocd[19] = (unsigned char)(cd_off >> 24);
    eocd[20] = 0; eocd[21] = 0;
    if (raw_write(fd, eocd, 22, &zip_off) < 0) return -1;
    return 0;
}