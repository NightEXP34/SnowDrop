#include "zip_installer.h"
#include "wifi_mgr.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#define ZIP_MAX_ENTRIES   512
#define ZIP_MAX_TOTAL     (128u * 1024u * 1024u)
#define ZIP_TMP_DIR       ".snowdrop-tmp"
#define DEFAULT_REGISTRY  "/usr/data/fiio/third_party_apps.json"

/* CRC-32 (IEEE 802.3, reflected, poly 0xEDB88320) */

static uint32_t crc_table[256];
static int crc_table_ready;

static void crc32_init(void)
{
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
        crc_table[i] = c;
    }
    crc_table_ready = 1;
}

static uint32_t crc32_buf(const uint8_t *data, size_t len)
{
    if (!crc_table_ready)
        crc32_init();
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; i++)
        crc = crc_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFFu;
}

/* Filesystem helpers */

static int mkdir_p(const char *path, mode_t mode)
{
    char buf[1024];
    size_t len = strlen(path);
    if (len == 0 || len >= sizeof(buf))
        return -1;
    memcpy(buf, path, len + 1);
    for (size_t i = 1; i < len; i++) {
        if (buf[i] == '/') {
            buf[i] = '\0';
            if (mkdir(buf, mode) != 0 && errno != EEXIST)
                return -1;
            buf[i] = '/';
        }
    }
    if (mkdir(buf, mode) != 0 && errno != EEXIST)
        return -1;
    return 0;
}

static int write_all(int fd, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        off += (size_t)n;
    }
    if (fsync(fd) != 0)
        return -1;
    return 0;
}

static int rm_rf(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return 0;
    if (!S_ISDIR(st.st_mode)) {
        unlink(path);
        return 0;
    }
    DIR *d = opendir(path);
    if (!d)
        return -1;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        char child[1024];
        snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
        rm_rf(child);
    }
    closedir(d);
    return rmdir(path);
}

uint32_t zip_cleanup_tmp(const char *sd_root)
{
    char path[1024];
    uint32_t removed = 0;
    if (!sd_root)
        return 0;
    snprintf(path, sizeof(path), "%s/%s", sd_root, ZIP_TMP_DIR);
    DIR *d = opendir(path);
    if (!d)
        return 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        char child[1024];
        snprintf(child, sizeof(child), "%s/%s", path, de->d_name);
        rm_rf(child);
        removed++;
    }
    closedir(d);
    rmdir(path);
    return removed;
}

/* RFC 1951 DEFLATE decoder */

typedef struct {
    const uint8_t *in;
    size_t in_len;
    size_t in_pos;
    int bit_buf;
    int bit_cnt;

    uint8_t *out;
    size_t out_len;
    size_t out_cap;

    int error;
} bitreader;

static int br_bit(bitreader *br)
{
    if (br->bit_cnt == 0) {
        if (br->in_pos >= br->in_len) {
            br->error = 1;
            return 0;
        }
        br->bit_buf = br->in[br->in_pos++];
        br->bit_cnt = 8;
    }
    int b = br->bit_buf & 1;
    br->bit_buf >>= 1;
    br->bit_cnt--;
    return b;
}

static unsigned br_bits(bitreader *br, int n)
{
    unsigned v = 0;
    for (int i = 0; i < n; i++)
        v |= (unsigned)br_bit(br) << i;
    return v;
}

static int out_put(bitreader *br, uint8_t byte)
{
    if (br->out_len >= br->out_cap) {
        br->error = 1;
        return -1;
    }
    br->out[br->out_len++] = byte;
    return 0;
}

typedef struct {
    int counts[16];
    int symbols[288];
} huffman;

static int huff_build(huffman *h, const int *lengths, int n)
{
    memset(h->counts, 0, sizeof(h->counts));
    for (int i = 0; i < n; i++)
        h->counts[lengths[i]]++;
    h->counts[0] = 0;
    int left = 1;
    for (int len = 1; len <= 15; len++) {
        left <<= 1;
        left -= h->counts[len];
        if (left < 0)
            return -1;
    }
    if (left < 0)
        return -1;
    int offs[16];
    offs[1] = 0;
    for (int len = 1; len < 15; len++)
        offs[len + 1] = offs[len] + h->counts[len];
    for (int i = 0; i < n; i++)
        if (lengths[i])
            h->symbols[offs[lengths[i]]++] = i;
    return 0;
}

static int huff_decode(bitreader *br, const huffman *h)
{
    int code = 0, first = 0, index = 0;
    for (int len = 1; len <= 15; len++) {
        code |= br_bit(br);
        int count = h->counts[len];
        if (code - first < count)
            return h->symbols[index + (code - first)];
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    br->error = 1;
    return -1;
}

static const unsigned char clcl_order[19] = {
    16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15
};

static int inflate_block(bitreader *br, const huffman *lit, const huffman *dist)
{
    static const int extra_bits[30] = {
        0,0,0,0,0,0,0,0, 1,1,1,1, 2,2,2,2,
        3,3,3,3, 4,4,4,4, 5,5,5,5, 0,0
    };
    static const int base_vals[30] = {
        3,4,5,6,7,8,9,10, 11,13,15,17, 19,23,27,31,
        35,43,51,59, 67,83,99,115, 131,163,195,227, 258,258
    };
    static const int dextra[30] = {
        0,0,0,0, 1,1, 2,2, 3,3, 4,4, 5,5, 6,6,
        7,7, 8,8, 9,9, 10,10, 11,11, 12,12, 13,13
    };
    static const int dbase[30] = {
        1,2,3,4, 5,7, 9,13, 17,25, 33,49, 65,97,
        129,193, 257,385, 513,769, 1025,1537, 2049,3073,
        4097,6145, 8193,12289, 16385,24577
    };
    for (;;) {
        int sym = huff_decode(br, lit);
        if (br->error)
            return -1;
        if (sym < 256) {
            if (out_put(br, (uint8_t)sym) != 0)
                return -1;
        } else if (sym == 256) {
            return 0;
        } else {
            int idx = sym - 257;
            if (idx >= 30) {
                br->error = 1;
                return -1;
            }
            int length = base_vals[idx] + (int)br_bits(br, extra_bits[idx]);
            int dsym = huff_decode(br, dist);
            if (br->error || dsym < 0 || dsym >= 30)
                return -1;
            int dist_len = dbase[dsym] + (int)br_bits(br, dextra[dsym]);
            if ((size_t)dist_len > br->out_len) {
                br->error = 1;
                return -1;
            }
            for (int i = 0; i < length; i++) {
                if (out_put(br, br->out[br->out_len - dist_len]) != 0)
                    return -1;
            }
        }
    }
}

static int inflate_stored(bitreader *br)
{
    br->bit_buf = 0;
    br->bit_cnt = 0;
    if (br->in_pos + 4 > br->in_len) {
        br->error = 1;
        return -1;
    }
    unsigned len = (unsigned)br->in[br->in_pos] | ((unsigned)br->in[br->in_pos + 1] << 8);
    unsigned nlen = (unsigned)br->in[br->in_pos + 2] | ((unsigned)br->in[br->in_pos + 3] << 8);
    br->in_pos += 4;
    if (len != (~nlen & 0xFFFFu) || br->in_pos + len > br->in_len) {
        br->error = 1;
        return -1;
    }
    for (unsigned i = 0; i < len; i++)
        if (out_put(br, br->in[br->in_pos + i]) != 0)
            return -1;
    br->in_pos += len;
    return 0;
}

static int inflate_fixed(bitreader *br)
{
    int lit_lengths[288], dist_lengths[30];
    for (int i = 0; i < 144; i++) lit_lengths[i] = 8;
    for (int i = 144; i < 256; i++) lit_lengths[i] = 9;
    for (int i = 256; i < 280; i++) lit_lengths[i] = 7;
    for (int i = 280; i < 288; i++) lit_lengths[i] = 8;
    for (int i = 0; i < 30; i++) dist_lengths[i] = 5;
    huffman lit, dist;
    if (huff_build(&lit, lit_lengths, 288) != 0 || huff_build(&dist, dist_lengths, 30) != 0) {
        br->error = 1;
        return -1;
    }
    return inflate_block(br, &lit, &dist);
}

static int inflate_dynamic(bitreader *br)
{
    int hlit = (int)br_bits(br, 5) + 257;
    int hdist = (int)br_bits(br, 5) + 1;
    int hclen = (int)br_bits(br, 4) + 4;
    if (hlit > 288 || hdist > 30) {
        br->error = 1;
        return -1;
    }
    int cl_lengths[19] = {0};
    for (int i = 0; i < hclen; i++)
        cl_lengths[clcl_order[i]] = (int)br_bits(br, 3);
    huffman clh;
    if (huff_build(&clh, cl_lengths, 19) != 0) {
        br->error = 1;
        return -1;
    }
    int lengths[288 + 30];
    int need = hlit + hdist;
    int i = 0;
    while (i < need) {
        int sym = huff_decode(br, &clh);
        if (br->error || sym < 0)
            return -1;
        if (sym < 16) {
            lengths[i++] = sym;
        } else if (sym == 16) {
            if (i == 0) {
                br->error = 1;
                return -1;
            }
            int prev = lengths[i - 1];
            int rep = 3 + (int)br_bits(br, 2);
            while (rep-- > 0 && i < need)
                lengths[i++] = prev;
        } else if (sym == 17) {
            int rep = 3 + (int)br_bits(br, 3);
            while (rep-- > 0 && i < need)
                lengths[i++] = 0;
        } else {
            int rep = 11 + (int)br_bits(br, 7);
            while (rep-- > 0 && i < need)
                lengths[i++] = 0;
        }
    }
    if (br->error || i != need) {
        br->error = 1;
        return -1;
    }
    huffman lit, dist;
    if (huff_build(&lit, lengths, hlit) != 0 || huff_build(&dist, lengths + hlit, hdist) != 0) {
        br->error = 1;
        return -1;
    }
    return inflate_block(br, &lit, &dist);
}

/* Decompresses raw RFC 1951 data into a fresh malloc'd buffer.
 * Returns buffer on success (caller frees), NULL on failure. */
static uint8_t *inflate_raw(const uint8_t *src, size_t src_len, size_t out_hint, size_t *out_len)
{
    bitreader br;
    memset(&br, 0, sizeof(br));
    br.in = src;
    br.in_len = src_len;
    br.out_cap = out_hint > 0 ? out_hint : 4096;
    br.out = malloc(br.out_cap);
    if (!br.out)
        return NULL;
    for (;;) {
        int bfinal = br_bit(&br);
        int btype = (int)br_bits(&br, 2);
        if (br.error)
            break;
        if (btype == 0) {
            if (inflate_stored(&br) != 0)
                break;
        } else if (btype == 1) {
            if (inflate_fixed(&br) != 0)
                break;
        } else if (btype == 2) {
            if (inflate_dynamic(&br) != 0)
                break;
        } else {
            br.error = 1;
            break;
        }
        if (bfinal)
            break;
    }
    if (br.error) {
        free(br.out);
        return NULL;
    }
    *out_len = br.out_len;
    return br.out;
}
/* ZIP parsing and installation */

static uint16_t rd16(const uint8_t *p)
{
    return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t rd32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

typedef struct {
    char name[512];
    uint32_t offset;
    uint32_t crc32;
    uint32_t comp_size;
    uint32_t uncomp_size;
    uint16_t method;
    uint32_t ext_attr;
} zip_entry_t;

static int path_is_safe(const char *name)
{
    if (!name || !name[0])
        return 0;
    if (name[0] == '/' || name[0] == '\\')
        return 0;
    for (const char *p = name; *p; p++) {
        unsigned char c = (unsigned char)*p;
        if (c < 0x20)
            return 0;
        if (strchr("<>:\"|?*", c))
            return 0;
    }
    const char *p = name;
    while (*p) {
        const char *seg = p;
        while (*p && *p != '/')
            p++;
        size_t len = (size_t)(p - seg);
        if (len == 2 && seg[0] == '.' && seg[1] == '.')
            return 0;
        if (*p == '/')
            p++;
    }
    return 1;
}

static int sanitize_folder(const char *src, char *out, size_t cap)
{
    size_t j = 0;
    for (const char *p = src; *p && j + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (isalnum(c) || c == '_' || c == '-')
            out[j++] = (char)tolower(c);
    }
    out[j] = '\0';
    return j > 0;
}

static int parse_zip(const uint8_t *data, size_t len, zip_entry_t *entries, int *count)
{
    *count = 0;
    if (len < 22)
        return -1;
    size_t eocd = (size_t)-1;
    size_t start = len >= 22 + 65536 ? len - (22 + 65536) : 0;
    for (size_t i = start; i + 22 <= len; i++) {
        if (rd32(data + i) == 0x06054b50u)
            eocd = i;
    }
    if (eocd == (size_t)-1)
        return -1;
    uint16_t total = rd16(data + eocd + 10);
    uint32_t cd_off = rd32(data + eocd + 16);
    if (total > ZIP_MAX_ENTRIES || (size_t)cd_off + 22 > len)
        return -1;
    size_t p = cd_off;
    for (uint16_t i = 0; i < total; i++) {
        if (p + 46 > len || rd32(data + p) != 0x02014b50u)
            return -1;
        zip_entry_t *e = &entries[*count];
        uint16_t nlen = rd16(data + p + 28);
        uint16_t elen = rd16(data + p + 30);
        uint16_t clen = rd16(data + p + 32);
        if (p + 46 + nlen > len || nlen == 0 || nlen >= sizeof(e->name))
            return -1;
        memcpy(e->name, data + p + 46, nlen);
        e->name[nlen] = '\0';
        e->crc32 = rd32(data + p + 16);
        e->comp_size = rd32(data + p + 20);
        e->uncomp_size = rd32(data + p + 24);
        e->method = rd16(data + p + 10);
        e->ext_attr = rd32(data + p + 38);
        e->offset = rd32(data + p + 42);
        p += 46 + (size_t)nlen + elen + clen;
        (*count)++;
    }
    return 0;
}static int extract_entry(const uint8_t *data, size_t len, const zip_entry_t *e,
                         const char *stage_dir)
{
    if (e->offset + 30 > len || rd32(data + e->offset) != 0x04034b50u)
        return -1;
    uint16_t nlen = rd16(data + e->offset + 26);
    uint16_t elen = rd16(data + e->offset + 28);
    size_t dstart = (size_t)e->offset + 30 + nlen + elen;
    if (dstart + e->comp_size > len)
        return -1;
    const uint8_t *comp = data + dstart;

    uint8_t *out = NULL;
    size_t out_len = 0;
    if (e->method == 0) {
        if (e->comp_size != e->uncomp_size)
            return -1;
        out = malloc(e->comp_size ? e->comp_size : 1);
        if (!out)
            return -1;
        memcpy(out, comp, e->comp_size);
        out_len = e->comp_size;
    } else if (e->method == 8) {
        out = inflate_raw(comp, e->comp_size, e->uncomp_size ? e->uncomp_size : 4096, &out_len);
        if (!out)
            return -1;
    } else {
        return -1;
    }
    if (out_len != e->uncomp_size || crc32_buf(out, out_len) != e->crc32) {
        free(out);
        return -1;
    }

    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", stage_dir, e->name);
    size_t nlen_sz = strlen(e->name);
    if (nlen_sz && e->name[nlen_sz - 1] == '/') {
        free(out);
        return mkdir_p(path, 0755);
    }
    char dir[1024];
    snprintf(dir, sizeof(dir), "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash && slash != dir) {
        *slash = '\0';
        if (mkdir_p(dir, 0755) != 0) {
            free(out);
            return -1;
        }
    }
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0) {
        free(out);
        return -1;
    }
    int rc = write_all(fd, out, out_len);
    close(fd);
    free(out);
    return rc;
}

static int copy_file(const char *src, const char *dst)
{
    int in = open(src, O_RDONLY);
    if (in < 0)
        return -1;
    unlink(dst); /* avoid ETXTBSY when overwriting a running binary */
    int out = open(dst, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out < 0) {
        close(in);
        return -1;
    }
    uint8_t buf[8192];
    int rc = 0;
    for (;;) {
        ssize_t n = read(in, buf, sizeof(buf));
        if (n < 0) {
            if (errno == EINTR)
                continue;
            rc = -1;
            break;
        }
        if (n == 0)
            break;
        if (write_all(out, buf, (size_t)n) != 0) {
            rc = -1;
            break;
        }
    }
    close(in);
    close(out);
    return rc;
}

static int copy_tree(const char *src_dir, const char *dst_dir)
{
    DIR *d = opendir(src_dir);
    if (!d)
        return -1;
    struct dirent *de;
    int rc = 0;
    while ((de = readdir(d)) != NULL) {
        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        char src[900], dst[1000];
        snprintf(src, sizeof(src), "%s/%s", src_dir, de->d_name);
        snprintf(dst, sizeof(dst), "%s/%s", dst_dir, de->d_name);
        struct stat fst;
        if (stat(src, &fst) != 0)
            continue;
        if (S_ISDIR(fst.st_mode)) {
            if (mkdir_p(dst, 0755) != 0 || copy_tree(src, dst) != 0) {
                rc = -1;
                break;
            }
        } else if (copy_file(src, dst) != 0) {
            rc = -1;
            break;
        }
    }
    closedir(d);
    return rc;
}

static int register_experimental(const char *registry_path, const char *folder,
                                 const char *name, const char *executable)
{
    char bak[600];
    snprintf(bak, sizeof(bak), "%s.bak", registry_path);
    if (copy_file(registry_path, bak) != 0)
        return -1;

    FILE *f = fopen(registry_path, "rb");
    char existing[8192] = "";
    size_t existing_len = 0;
    if (f) {
        existing_len = fread(existing, 1, sizeof(existing) - 1, f);
        existing[existing_len] = '\0';
        fclose(f);
    }

    char entry[512];
    snprintf(entry, sizeof(entry),
             "{\"name\":\"%s\",\"folder\":\"%s\",\"executable\":\"%s\",\"experimental\":true}",
             name, folder, executable);

    char tmp[700];
    snprintf(tmp, sizeof(tmp), "%s.tmp", registry_path);
    FILE *out = fopen(tmp, "wb");
    if (!out)
        return -1;
    int rc = 0;
    const char *body = existing;
    size_t blen = existing_len;
    while (blen && (body[blen - 1] == ' ' || body[blen - 1] == '\n' ||
                    body[blen - 1] == '\r' || body[blen - 1] == '\t'))
        blen--;
    if (blen == 0) {
        body = "[";
        blen = 1;
    } else if (body[blen - 1] == ']') {
        blen--;
        while (blen && (body[blen - 1] == ' ' || body[blen - 1] == '\n' ||
                        body[blen - 1] == '\r' || body[blen - 1] == '\t'))
            blen--;
    }
    if (fwrite(body, 1, blen, out) != blen)
        rc = -1;
    if (rc == 0) {
        if (blen > 1 && body[blen - 1] != '[')
            fputc(',', out);
        fprintf(out, "%s]", entry);
    }
    if (fflush(out) != 0 || fsync(fileno(out)) != 0)
        rc = -1;
    fclose(out);
    if (rc != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, registry_path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}int zip_install_applet(const char *sd_root,
                       const char *zip_path,
                       int experimental_register,
                       const char *registry_path,
                       zip_install_result_t *res)
{
    if (!res)
        return 1;
    memset(res, 0, sizeof(*res));
    if (!sd_root || !sd_root[0] || !zip_path || !zip_path[0]) {
        snprintf(res->message, sizeof(res->message), "sd_root and zip_path are required");
        return 1;
    }
    if (!registry_path || !registry_path[0])
        registry_path = DEFAULT_REGISTRY;

    int fd = open(zip_path, O_RDONLY);
    if (fd < 0) {
        snprintf(res->message, sizeof(res->message), "cannot open zip: %s", strerror(errno));
        return 2;
    }
    struct stat zst;
    if (fstat(fd, &zst) != 0 || !S_ISREG(zst.st_mode) || zst.st_size <= 0) {
        close(fd);
        snprintf(res->message, sizeof(res->message), "zip path is not a regular file");
        return 2;
    }
    size_t zlen = (size_t)zst.st_size;
    uint8_t *data = malloc(zlen);
    if (!data) {
        close(fd);
        snprintf(res->message, sizeof(res->message), "out of memory");
        return 3;
    }
    size_t got = 0;
    while (got < zlen) {
        ssize_t n = read(fd, data + got, zlen - got);
        if (n < 0) {
            if (errno == EINTR)
                continue;
            free(data);
            close(fd);
            snprintf(res->message, sizeof(res->message), "read error: %s", strerror(errno));
            return 2;
        }
        if (n == 0)
            break;
        got += (size_t)n;
    }
    close(fd);
    if (got != zlen) {
        free(data);
        snprintf(res->message, sizeof(res->message), "short read on zip");
        return 2;
    }

    static zip_entry_t entries[ZIP_MAX_ENTRIES];
    int count = 0;
    if (parse_zip(data, zlen, entries, &count) != 0) {
        free(data);
        snprintf(res->message, sizeof(res->message), "not a valid zip archive");
        return 2;
    }

    uint64_t total_uncomp = 0;
    for (int i = 0; i < count; i++) {
        if (!path_is_safe(entries[i].name)) {
            free(data);
            res->is_safety_error = 1;
            snprintf(res->message, sizeof(res->message), "unsafe entry name: %s", entries[i].name);
            return 4;
        }
        if (((entries[i].ext_attr >> 16) & 0xF000u) == 0xA000u) {
            free(data);
            res->is_safety_error = 1;
            snprintf(res->message, sizeof(res->message), "symlink entry rejected: %s", entries[i].name);
            return 4;
        }
        total_uncomp += entries[i].uncomp_size;
        if (total_uncomp > ZIP_MAX_TOTAL) {
            free(data);
            res->is_safety_error = 1;
            snprintf(res->message, sizeof(res->message), "zip bomb: uncompressed size exceeds 128 MB");
            return 5;
        }
    }

    char tmp_root[600], stage_dir[700];
    snprintf(tmp_root, sizeof(tmp_root), "%s/%s", sd_root, ZIP_TMP_DIR);
    if (mkdir_p(tmp_root, 0700) != 0) {
        free(data);
        snprintf(res->message, sizeof(res->message), "cannot create %s: %s", tmp_root, strerror(errno));
        return 6;
    }
    snprintf(stage_dir, sizeof(stage_dir), "%s/stage_%d", tmp_root, (int)getpid());
    if (mkdir_p(stage_dir, 0700) != 0) {
        free(data);
        snprintf(res->message, sizeof(res->message), "cannot create staging dir: %s", strerror(errno));
        zip_cleanup_tmp(sd_root);
        return 6;
    }

    int fail = 0;
    for (int i = 0; i < count && !fail; i++) {
        if (extract_entry(data, zlen, &entries[i], stage_dir) != 0) {
            snprintf(res->message, sizeof(res->message), "failed to extract: %s", entries[i].name);
            fail = 1;
        }
    }
    free(data);
    if (fail) {
        zip_cleanup_tmp(sd_root);
        return 7;
    }

    char pkg_root[800];
    snprintf(pkg_root, sizeof(pkg_root), "%s", stage_dir);
    char appjson[900];
    snprintf(appjson, sizeof(appjson), "%s/app.json", pkg_root);
    struct stat st;
    if (stat(appjson, &st) != 0 || !S_ISREG(st.st_mode)) {
        /* Descend up to 3 levels into single-entry wrapper directories
         * (e.g. apps/disctransfer/app.json). */
        for (int level = 0; level < 3; level++) {
            DIR *d = opendir(pkg_root);
            if (!d)
                break;
            char wrapper[600] = "";
            int n = 0;
            struct dirent *de;
            while ((de = readdir(d)) != NULL) {
                if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
                    continue;
                n++;
                if (n > 1)
                    break;
                snprintf(wrapper, sizeof(wrapper), "%s", de->d_name);
            }
            closedir(d);
            if (n != 1)
                break;
            char next[900];
            snprintf(next, sizeof(next), "%s/%s", pkg_root, wrapper);
            snprintf(pkg_root, sizeof(pkg_root), "%s", next);
            snprintf(appjson, sizeof(appjson), "%s/app.json", pkg_root);
            if (stat(appjson, &st) == 0 && S_ISREG(st.st_mode))
                break;
        }
        if (stat(appjson, &st) != 0 || !S_ISREG(st.st_mode)) {
            zip_cleanup_tmp(sd_root);
            snprintf(res->message, sizeof(res->message), "app.json not found at package root");
            return 8;
        }
    }

    int afd = open(appjson, O_RDONLY);
    if (afd < 0) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "cannot read app.json: %s", strerror(errno));
        return 8;
    }
    char json[4096];
    ssize_t jn = read(afd, json, sizeof(json) - 1);
    close(afd);
    if (jn <= 0) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "app.json is empty");
        return 8;
    }
    json[jn] = '\0';

    if (!strstr(json, "\"schema_version\"") || !strstr(json, "\"executable\"")) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "app.json missing schema_version or executable");
        return 8;
    }

    char name[64] = "", executable[64] = "";
    const char *k = strstr(json, "\"name\"");
    if (k) {
        const char *q = strchr(k + 6, '"');
        if (q) {
            q++;
            const char *e2 = strchr(q, '"');
            if (e2 && (size_t)(e2 - q) < sizeof(name)) {
                memcpy(name, q, (size_t)(e2 - q));
                name[e2 - q] = '\0';
            }
        }
    }
    k = strstr(json, "\"executable\"");
    if (k) {
        const char *q = strchr(k + 12, '"');
        if (q) {
            q++;
            const char *e2 = strchr(q, '"');
            if (e2 && (size_t)(e2 - q) < sizeof(executable)) {
                memcpy(executable, q, (size_t)(e2 - q));
                executable[e2 - q] = '\0';
            }
        }
    }

    const char *base = strrchr(pkg_root, '/');
    base = base ? base + 1 : pkg_root;
    if (!name[0])
        snprintf(name, sizeof(name), "%s", base);
    if (!executable[0])
        snprintf(executable, sizeof(executable), "%s", base);
    if (!sanitize_folder(name, res->folder_name, sizeof(res->folder_name)))
        snprintf(res->folder_name, sizeof(res->folder_name), "app");
    snprintf(res->app_name, sizeof(res->app_name), "%s", name);
    snprintf(res->executable, sizeof(res->executable), "%s", executable);

    if (strstr(executable, "..") || strchr(executable, '/')) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "executable name is invalid: %s", executable);
        return 9;
    }

    char exec_path[900];
    snprintf(exec_path, sizeof(exec_path), "%s/%s", pkg_root, executable);
    if (stat(exec_path, &st) != 0 || !S_ISREG(st.st_mode)) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "executable not found: %s", executable);
        return 9;
    }

    /* MIPS32 little-endian ELF or shell script check. */
    {
        uint8_t hdr[20];
        int fd = open(exec_path, O_RDONLY);
        ssize_t n = (fd >= 0) ? read(fd, hdr, sizeof(hdr)) : -1;
        if (fd >= 0) close(fd);
        int ok = (n >= 20 && hdr[0] == 0x7F && hdr[1] == 'E' && hdr[2] == 'L' &&
                  hdr[3] == 'F' && hdr[4] == 1 && hdr[5] == 1 &&
                  ((uint16_t)hdr[18] | ((uint16_t)hdr[19] << 8)) == 8) ||
                 (n >= 2 && hdr[0] == '#' && hdr[1] == '!');
        if (!ok) {
            zip_cleanup_tmp(sd_root);
            res->is_safety_error = 1;
            if (n >= 4 && hdr[0] == 0x7F && hdr[1] == 'E' && hdr[2] == 'L' && hdr[3] == 'F')
                snprintf(res->message, sizeof(res->message), "Wrong CPU arch (not MIPS32)");
            else
                snprintf(res->message, sizeof(res->message), "Not a Disc binary or script");
            return 9;
        }
    }

    char apps_dir[600], dest_dir[700];
    snprintf(apps_dir, sizeof(apps_dir), "%s/apps", sd_root);
    snprintf(dest_dir, sizeof(dest_dir), "%s/%s", apps_dir, res->folder_name);
    if (mkdir_p(apps_dir, 0755) != 0) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "cannot create apps dir: %s", strerror(errno));
        return 10;
    }
    if (mkdir_p(dest_dir, 0755) != 0) {
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "cannot create %s: %s", dest_dir, strerror(errno));
        return 10;
    }

    /* Detect update vs. fresh install BEFORE touching the destination. */
    char dest_appjson[900];
    snprintf(dest_appjson, sizeof(dest_appjson), "%s/app.json", dest_dir);
    res->was_existing = (stat(dest_appjson, &st) == 0 && S_ISREG(st.st_mode)) ? 1 : 0;

    /* Atomic .prev backup for rollback on update failure. */
    char prev_path[1000];
    int have_prev = 0;
    if (res->was_existing) {
        snprintf(prev_path, sizeof(prev_path), "%s/%s.prev", dest_dir, executable);
        char exec_now[1000];
        snprintf(exec_now, sizeof(exec_now), "%s/%s", dest_dir, executable);
        if (stat(exec_now, &st) == 0 && S_ISREG(st.st_mode)) {
            if (copy_file(exec_now, prev_path) == 0)
                have_prev = 1;
        }
    }

    if (copy_tree(pkg_root, dest_dir) != 0) {
        if (res->was_existing && have_prev) {
            /* Restore the previous working executable; never delete it. */
            char exec_now[1000];
            snprintf(exec_now, sizeof(exec_now), "%s/%s", dest_dir, executable);
            if (rename(prev_path, exec_now) != 0)
                copy_file(prev_path, exec_now);
        } else if (!res->was_existing) {
            rm_rf(dest_dir);
        }
        zip_cleanup_tmp(sd_root);
        snprintf(res->message, sizeof(res->message), "cannot copy package contents");
        return 10;
    }

    char final_exec[1000];
    snprintf(final_exec, sizeof(final_exec), "%s/%s", dest_dir, executable);
    /* Best-effort: FAT32/exFAT may return EPERM/ENOSYS for chmod. */
    (void)chmod(final_exec, 0755);
    snprintf(res->install_path, sizeof(res->install_path), "%s", dest_dir);

    if (os_is_diskos()) {
        /* diskOS: write managed app.conf; skip the StockOS registry. */
        if (diskos_sync_app_conf(res->folder_name, name, final_exec) != 0)
            fprintf(stderr, "diskos: failed to sync app.conf for %s\n", res->folder_name);
    } else if (experimental_register != 0) {
        if (register_experimental(registry_path, res->folder_name, name, executable) != 0) {
            rm_rf(dest_dir);
            zip_cleanup_tmp(sd_root);
            snprintf(res->message, sizeof(res->message), "registry update failed: %s", registry_path);
            return 12;
        }
        res->registered_experimental = 1;
    }

    zip_cleanup_tmp(sd_root);
    res->ok = 1;
    snprintf(res->message, sizeof(res->message), "installed %s to %s", name, dest_dir);
    return 0;
}

/* Metadata tracking */

static void json_sanitize(const char *src, char *dst, size_t cap)
{
    size_t j = 0;
    for (const char *p = src; p && *p && j + 1 < cap; p++) {
        unsigned char c = (unsigned char)*p;
        if (c == '"' || c == '\\') {
            if (j + 2 >= cap)
                break;
            dst[j++] = '\\';
            dst[j++] = (char)c;
        } else if (c == '\n' || c == '\r' || c == '\t') {
            if (j + 2 >= cap)
                break;
            dst[j++] = '\\';
            dst[j++] = (c == '\n') ? 'n' : (c == '\r') ? 'r' : 't';
        } else if (c < 0x20) {
            continue;
        } else {
            dst[j++] = (char)c;
        }
    }
    dst[j] = '\0';
}

int zip_write_meta(const char *app_dir, const char *repo, const char *tag, const char *source)
{
    if (!app_dir || !app_dir[0])
        return -1;
    char repo_s[96], tag_s[32], src_s[24];
    json_sanitize(repo ? repo : "", repo_s, sizeof(repo_s));
    json_sanitize(tag ? tag : "", tag_s, sizeof(tag_s));
    json_sanitize(source ? source : "", src_s, sizeof(src_s));

    char final_path[1100], tmp_path[1100];
    snprintf(final_path, sizeof(final_path), "%s/.snowdrop-meta.json", app_dir);
    snprintf(tmp_path, sizeof(tmp_path), "%s/.snowdrop-meta.tmp", app_dir);

    int fd = open(tmp_path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    char buf[300];
    int n = snprintf(buf, sizeof(buf),
                     "{\"repo\":\"%s\",\"tag\":\"%s\",\"source\":\"%s\"}",
                     repo_s, tag_s, src_s);
    int rc = (n > 0 && (size_t)n < sizeof(buf)) ? write_all(fd, buf, (size_t)n) : -1;
    close(fd);
    if (rc != 0) {
        unlink(tmp_path);
        return -1;
    }
    if (rename(tmp_path, final_path) != 0) {
        unlink(tmp_path);
        return -1;
    }
    return 0;
}

/* Extracts the value of a simple "key":"value" JSON string field. */
static int json_get_string(const char *json, const char *key, char *out, size_t cap)
{
    char needle[80];
    snprintf(needle, sizeof(needle), "\"%s\"", key);
    const char *k = strstr(json, needle);
    if (!k)
        return -1;
    const char *q = strchr(k + strlen(needle), '"');
    if (!q)
        return -1;
    q++;
    size_t j = 0;
    while (*q && *q != '"' && j + 1 < cap) {
        char c = *q;
        if (c == '\\' && q[1]) {
            q++;
            switch (*q) {
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            default: c = *q; break;
            }
        }
        out[j++] = c;
        q++;
    }
    out[j] = '\0';
    return 0;
}

static int read_small_file(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    ssize_t n = read(fd, buf, cap - 1);
    close(fd);
    if (n < 0)
        return -1;
    buf[n] = '\0';
    return 0;
}

int zip_read_meta(const char *app_dir, zip_app_meta_t *out)
{
    if (!app_dir || !out)
        return -1;
    memset(out, 0, sizeof(*out));

    const char *slash = strrchr(app_dir, '/');
    const char *base = (slash && slash[1]) ? slash + 1 : app_dir;
    snprintf(out->folder, sizeof(out->folder), "%s", base);

    char buf[4096];
    char path[1100];
    snprintf(path, sizeof(path), "%s/app.json", app_dir);
    if (read_small_file(path, buf, sizeof(buf)) == 0) {
        out->exists = 1;
        json_get_string(buf, "name", out->name, sizeof(out->name));
        json_get_string(buf, "executable", out->executable, sizeof(out->executable));
    }

    snprintf(path, sizeof(path), "%s/.snowdrop-meta.json", app_dir);
    if (read_small_file(path, buf, sizeof(buf)) == 0) {
        json_get_string(buf, "repo", out->repo, sizeof(out->repo));
        json_get_string(buf, "tag", out->tag, sizeof(out->tag));
        json_get_string(buf, "source", out->source, sizeof(out->source));
    }

    if (out->name[0] == '\0')
        snprintf(out->name, sizeof(out->name), "%s", out->folder);
    if (out->source[0] == '\0') {
        if (strcasecmp(out->folder, "snowdrop") == 0)
            snprintf(out->source, sizeof(out->source), "self");
        else
            snprintf(out->source, sizeof(out->source), "local");
    }
    return 0;
}

/* --- diskOS Hybrid Bridge: managed app.conf --- */

static int folder_is_safe(const char *folder)
{
    if (!folder || !folder[0])
        return 0;
    if (strcmp(folder, ".") == 0 || strcmp(folder, "..") == 0)
        return 0;
    if (folder[0] == '.')
        return 0;
    if (strchr(folder, '/') != NULL)
        return 0;
    if (strstr(folder, "..") != NULL)
        return 0;
    return 1;
}

int diskos_sync_app_conf(const char *folder, const char *display_name, const char *exec_abs_path)
{
    if (!folder_is_safe(folder))
        return -1;
    if (!exec_abs_path || exec_abs_path[0] != '/' ||
        strchr(exec_abs_path, '\r') || strchr(exec_abs_path, '\n'))
        return -1;

    const char *apps_dir = os_get_diskos_apps_dir();
    char dir[1024], conf[1100], tmp[1100];
    snprintf(dir, sizeof(dir), "%s/%s", apps_dir, folder);
    if (mkdir_p(apps_dir, 0755) != 0)
        return -1;
    if (mkdir_p(dir, 0755) != 0)
        return -1;
    snprintf(conf, sizeof(conf), "%s/app.conf", dir);
    snprintf(tmp, sizeof(tmp), "%s/app.conf.tmp", dir);

    /* Never clobber a user-created manual app.conf. */
    struct stat st;
    if (stat(conf, &st) == 0 && S_ISREG(st.st_mode)) {
        char buf[4096];
        if (read_small_file(conf, buf, sizeof(buf)) == 0 &&
            strstr(buf, DISKOS_MANAGED_MARKER) == NULL)
            return 0;
    }

    char name[256];
    size_t j = 0;
    if (display_name) {
        for (const char *p = display_name; *p && j + 1 < sizeof(name); p++) {
            if (*p != '\r' && *p != '\n')
                name[j++] = *p;
        }
    }
    name[j] = '\0';
    if (!name[0])
        snprintf(name, sizeof(name), "%s", folder);

    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    char body[1024];
    int n = snprintf(body, sizeof(body), "%s\nname=%s\nexec=%s\n",
                     DISKOS_MANAGED_MARKER, name, exec_abs_path);
    int rc = (n > 0 && (size_t)n < sizeof(body)) ? write_all(fd, body, (size_t)n) : -1;
    if (rc == 0) fsync(fd);
    close(fd);
    if (rc != 0) {
        unlink(tmp);
        return -1;
    }
    if (rename(tmp, conf) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

int diskos_remove_app_conf(const char *folder)
{
    if (!folder_is_safe(folder) || strcasecmp(folder, "snowdrop") == 0)
        return -1;

    const char *apps_dir = os_get_diskos_apps_dir();
    char dir[1024], conf[1100];
    snprintf(dir, sizeof(dir), "%s/%s", apps_dir, folder);
    snprintf(conf, sizeof(conf), "%s/app.conf", dir);

    char buf[4096];
    if (read_small_file(conf, buf, sizeof(buf)) != 0)
        return 0; /* not present */
    if (strstr(buf, DISKOS_MANAGED_MARKER) == NULL)
        return 0; /* user-managed, leave alone */
    unlink(conf);
    rmdir(dir);
    return 0;
}

int diskos_sync_existing_apps(const char *sd_root)
{
    if (!os_is_diskos())
        return 0;
    if (!sd_root || !sd_root[0])
        return 0;

    const char *apps_dir = os_get_diskos_apps_dir();
    int count = 0;
    DIR *d = opendir(apps_dir);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d)) != NULL) {
            if (de->d_name[0] == '.')
                continue;
            count++;
        }
        closedir(d);
    }

    char sd_apps[700];
    snprintf(sd_apps, sizeof(sd_apps), "%s/apps", sd_root);
    d = opendir(sd_apps);
    if (!d)
        return 0;

    int synced = 0;
    struct dirent *de;
    while ((de = readdir(d)) != NULL) {
        if (de->d_name[0] == '.')
            continue;
        if (!folder_is_safe(de->d_name))
            continue;
        char app_dir[900], conf[1100];
        snprintf(app_dir, sizeof(app_dir), "%s/%s", sd_apps, de->d_name);
        struct stat st;
        if (stat(app_dir, &st) != 0 || !S_ISDIR(st.st_mode))
            continue;
        snprintf(conf, sizeof(conf), "%s/%s/app.conf", apps_dir, de->d_name);
        if (stat(conf, &st) == 0 && S_ISREG(st.st_mode))
            continue;
        zip_app_meta_t meta;
        if (zip_read_meta(app_dir, &meta) != 0 || !meta.exists)
            continue;
        if (!meta.executable[0])
            continue;
        if (count >= DISKOS_MAX_APPS)
            break;
        char exec_abs[1000];
        snprintf(exec_abs, sizeof(exec_abs), "%s/%s", app_dir, meta.executable);
        if (diskos_sync_app_conf(de->d_name, meta.name, exec_abs) == 0) {
            count++;
            synced++;
        }
    }
    closedir(d);
    return synced;
}