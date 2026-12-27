#include "qr_mini.h"
#include <string.h>

/* GF(256) with primitive polynomial 0x11D (x^8 + x^4 + x^3 + x^2 + 1) */
static int gf_log[256];
static int gf_exp[512];

static void gf_init(void)
{
    int x = 1;
    for (int i = 0; i < 255; i++) {
        gf_exp[i] = x;
        gf_log[x] = i;
        x <<= 1;
        if (x & 0x100) x ^= 0x11D;
    }
    for (int i = 255; i < 512; i++) gf_exp[i] = gf_exp[i - 255];
}

static uint8_t gf_mul(uint8_t a, uint8_t b)
{
    if (a == 0 || b == 0) return 0;
    return (uint8_t)gf_exp[gf_log[a] + gf_log[b]];
}

/* Reed-Solomon generator polynomial of degree n, coefficients highest-first, g[0] == 1 */
static void rs_generator(int n, uint8_t *g)
{
    memset(g, 0, (size_t)n + 1);
    g[0] = 1;
    int deg = 0;
    for (int i = 0; i < n; i++) {
        for (int j = deg + 1; j >= 1; j--)
            g[j] = (uint8_t)(g[j - 1] ^ gf_mul(g[j], (uint8_t)gf_exp[i]));
        deg++;
    }
}

/* Synthetic division: remainder of data(x) * x^n divided by generator */
static void rs_encode(const uint8_t *data, int k, const uint8_t *g, int n, uint8_t *ec)
{
    memset(ec, 0, (size_t)n);
    for (int i = 0; i < k; i++) {
        uint8_t factor = (uint8_t)(data[i] ^ ec[0]);
        memmove(&ec[0], &ec[1], (size_t)n - 1);
        ec[n - 1] = 0;
        for (int j = 0; j < n; j++)
            ec[j] ^= gf_mul(g[j + 1], factor);
    }
}

static void put_bits(uint8_t *buf, int *pos, uint32_t val, int n)
{
    for (int i = n - 1; i >= 0; i--) {
        buf[*pos] = (uint8_t)((val >> i) & 1u);
        (*pos)++;
    }
}

static int mask_bit(int mask, int r, int c)
{
    switch (mask) {
    case 0: return ((r + c) % 2) == 0;
    case 1: return (r % 2) == 0;
    case 2: return (c % 3) == 0;
    case 3: return ((r + c) % 3) == 0;
    case 4: return ((r / 2) + (c / 3)) % 2 == 0;
    case 5: return ((r * c) % 2) + ((r * c) % 3) == 0;
    case 6: return (((r * c) % 2) + ((r * c) % 3)) % 2 == 0;
    default: return (((r + c) % 2) + ((r * c) % 3)) % 2 == 0;
    }
}

/* Penalty score per ISO/IEC 18004 section 8.8.2 */
static int penalty(const uint8_t *g, int sz)
{
    int score = 0;
    /* Rule 1: runs of 5+ same-color modules in rows and columns */
    for (int rc = 0; rc < 2; rc++) {
        for (int i = 0; i < sz; i++) {
            int run = 1;
            for (int j = 1; j < sz; j++) {
                int cur = rc ? g[j * sz + i] : g[i * sz + j];
                int prev = rc ? g[(j - 1) * sz + i] : g[i * sz + (j - 1)];
                if (cur == prev) {
                    run++;
                } else {
                    if (run >= 5) score += run - 2;
                    run = 1;
                }
            }
            if (run >= 5) score += run - 2;
        }
    }
    /* Rule 2: 2x2 blocks of same color */
    for (int r = 0; r < sz - 1; r++)
        for (int c = 0; c < sz - 1; c++) {
            int v = g[r * sz + c];
            if (v == g[r * sz + c + 1] && v == g[(r + 1) * sz + c] && v == g[(r + 1) * sz + c + 1])
                score += 3;
        }
    /* Rule 3: finder-like patterns 10111010000 or 00001011101 */
    for (int rc = 0; rc < 2; rc++) {
        for (int i = 0; i < sz; i++) {
            for (int j = 0; j <= sz - 11; j++) {
                int m[11];
                for (int k = 0; k < 11; k++)
                    m[k] = rc ? g[(j + k) * sz + i] : g[i * sz + (j + k)];
                int a = 1, b = 0;
                for (int k = 0; k < 11; k++) {
                    int want = (k == 4 || k > 6) ? 1 : 0;
                    if (m[k] != want) a = 0;
                    want = (k < 4) ? 1 : 0;
                    if (m[k] != want) b = 0;
                }
                if (a || b) score += 40;
            }
        }
    }
    /* Rule 4: dark module proportion */
    int dark = 0;
    for (int i = 0; i < sz * sz; i++) dark += g[i];
    int pct = dark * 100 / (sz * sz);
    int prev5 = (pct / 5) * 5, next5 = prev5 + 5;
    int dprev = prev5 - 50; if (dprev < 0) dprev = -dprev;
    int dnext = next5 - 50; if (dnext < 0) dnext = -dnext;
    score += (dprev < dnext ? dprev : dnext) * 10;
    return score;
}

int qr_encode(const char *text, uint8_t *grid, int *size_out)
{
    if (!text || !grid || !size_out) return -1;

    size_t len = strlen(text);
    int size, data_cw, ec_cw, align_pos;
    if (len <= 32) {
        size = 25; data_cw = 34; ec_cw = 10; align_pos = 18;
    } else if (len <= 53) {
        size = 29; data_cw = 55; ec_cw = 15; align_pos = 22;
    } else {
        return -1;
    }

    gf_init();

    /* Bitstream: byte mode indicator 0100, 8-bit count, data, terminator, pad */
    uint8_t bits[8 * (64 + 8)];
    int pos = 0;
    put_bits(bits, &pos, 0x4, 4);
    put_bits(bits, &pos, (uint32_t)len, 8);
    for (size_t i = 0; i < len; i++)
        put_bits(bits, &pos, (uint8_t)text[i], 8);
    int cap = data_cw * 8;
    if (pos < cap)
        put_bits(bits, &pos, 0, (pos + 4 <= cap) ? 4 : cap - pos);
    while (pos % 8 != 0)
        bits[pos++] = 0;
    uint8_t pad = 0xEC;
    while (pos < cap) {
        put_bits(bits, &pos, pad, 8);
        pad = (pad == 0xEC) ? 0x11 : 0xEC;
    }

    uint8_t data[64], ec[16], gen[16];
    for (int i = 0; i < data_cw; i++) {
        uint8_t b = 0;
        for (int j = 0; j < 8; j++) b = (uint8_t)((b << 1) | bits[i * 8 + j]);
        data[i] = b;
    }
    rs_generator(ec_cw, gen);
    rs_encode(data, data_cw, gen, ec_cw, ec);

    /* Function modules: finder + separator, timing, alignment, dark module, format areas, version (n/a for v2/v3) */
    uint8_t fn[QR_MAX_SIZE * QR_MAX_SIZE];
    memset(fn, 0, (size_t)size * size);
    memset(grid, 0, (size_t)size * size);

    for (int r = 0; r < size; r++)
        for (int c = 0; c < size; c++) {
            int in_tl = r < 8 && c < 8;
            int in_tr = r < 8 && c >= size - 8;
            int in_bl = r >= size - 8 && c < 8;
            if (in_tl || in_tr || in_bl) fn[r * size + c] = 1;
        }
    for (int i = 8; i < size - 8; i++) {
        fn[6 * size + i] = 1;
        fn[i * size + 6] = 1;
    }
    for (int dr = -2; dr <= 2; dr++)
        for (int dc = -2; dc <= 2; dc++)
            fn[(align_pos + dr) * size + (align_pos + dc)] = 1;
    fn[(size - 8) * size + 8] = 1; /* dark module */
    for (int i = 0; i < 9; i++) {
        fn[8 * size + i] = 1;
        fn[i * size + 8] = 1;
    }
    for (int i = 0; i < 8; i++) {
        fn[8 * size + (size - 1 - i)] = 1;
        fn[(size - 1 - i) * size + 8] = 1;
    }

    /* Draw finder patterns and timing into grid */
    int fr[3][2] = { {0, 0}, {0, size - 7}, {size - 7, 0} };
    for (int f = 0; f < 3; f++) {
        for (int dr = 0; dr < 7; dr++)
            for (int dc = 0; dc < 7; dc++) {
                int dark = (dr == 0 || dr == 6 || dc == 0 || dc == 6 ||
                            (dr >= 2 && dr <= 4 && dc >= 2 && dc <= 4));
                grid[(fr[f][0] + dr) * size + (fr[f][1] + dc)] = (uint8_t)dark;
            }
    }
    for (int i = 8; i < size - 8; i++) {
        grid[6 * size + i] = (uint8_t)(i % 2 == 0);
        grid[i * size + 6] = (uint8_t)(i % 2 == 0);
    }
    for (int dr = -2; dr <= 2; dr++)
        for (int dc = -2; dc <= 2; dc++) {
            int dark = (dr == -2 || dr == 2 || dc == -2 || dc == 2 || (dr == 0 && dc == 0));
            grid[(align_pos + dr) * size + (align_pos + dc)] = (uint8_t)dark;
        }
    grid[(size - 8) * size + 8] = 1;

    /* Data placement: 2-column zigzag, bottom to top then top to bottom, skipping function modules and column 6 */
    const uint8_t *all = data;
    int total = data_cw + ec_cw;
    int bit_idx = 0;
    int upward = 1;
    for (int col = size - 1; col >= 1; col -= 2) {
        if (col == 6) col--;
        for (int i = 0; i < size; i++) {
            int r = upward ? (size - 1 - i) : i;
            for (int dc = 0; dc < 2; dc++) {
                int c = col - dc;
                if (fn[r * size + c]) continue;
                int bit = 0;
                if (bit_idx < total * 8) {
                    int byte = all[bit_idx / 8];
                    bit = (byte >> (7 - (bit_idx % 8))) & 1;
                }
                grid[r * size + c] = (uint8_t)bit;
                bit_idx++;
            }
        }
        upward = !upward;
    }

    /* Evaluate all 8 masks, keep the one with the lowest penalty */
    uint8_t best[QR_MAX_SIZE * QR_MAX_SIZE];
    memcpy(best, grid, (size_t)size * size);
    int best_mask = 0, best_score = 0;
    for (int mask = 0; mask < 8; mask++) {
        uint8_t cand[QR_MAX_SIZE * QR_MAX_SIZE];
        memcpy(cand, grid, (size_t)size * size);
        for (int r = 0; r < size; r++)
            for (int c = 0; c < size; c++)
                if (!fn[r * size + c] && mask_bit(mask, r, c))
                    cand[r * size + c] ^= 1;
        int sc = penalty(cand, size);
        if (mask == 0 || sc < best_score) {
            best_score = sc;
            best_mask = mask;
            memcpy(best, cand, (size_t)size * size);
        }
    }
    memcpy(grid, best, (size_t)size * size);

    /* Format info: ECC L = 01, mask 3 bits, BCH(15,5) with generator 0x537, XOR 0x5412 */
    uint32_t fmt_data = (uint32_t)((1 << 3) | best_mask);
    uint32_t rem = fmt_data << 10;
    for (int i = 14; i >= 10; i--)
        if (rem & (1u << i)) rem ^= 0x537u << (i - 10);
    uint32_t fmt = ((fmt_data << 10) | rem) ^ 0x5412u;

    /* Bits are written MSB first: bit 14 at (8,0), bit 0 at (5,8) around top-left;
     * split: bits 14..9 bottom-left column 8, bits 8..0 top-right row 8. */
    for (int i = 0; i <= 5; i++)
        grid[8 * size + i] = (uint8_t)((fmt >> (14 - i)) & 1u);
    grid[8 * size + 7] = (uint8_t)((fmt >> 8) & 1u);
    grid[8 * size + 8] = (uint8_t)((fmt >> 9) & 1u);
    for (int i = 9; i <= 14; i++)
        grid[(8 - (i - 8)) * size + 8] = (uint8_t)((fmt >> (14 - i)) & 1u);
    for (int i = 0; i < 7; i++)
        grid[(size - 1 - i) * size + 8] = (uint8_t)((fmt >> i) & 1u);
    for (int i = 8; i < 15; i++)
        grid[8 * size + (size - 15 + i)] = (uint8_t)((fmt >> (14 - i)) & 1u);

    *size_out = size;
    return 0;
}