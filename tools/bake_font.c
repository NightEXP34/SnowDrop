/* SPDX-License-Identifier: MIT */
/* bake_font.c - host utility: bake M PLUS Rounded 1c into src/font_rounded.h
 *
 * Usage: bake_font <medium.ttf> <bold.ttf> <extrabold.ttf> <output.h>
 *
 * Bakes 6 sizes with 4-bit packed grayscale alpha:
 *   RFONT_12 (12px, medium), RFONT_14 (14px, bold), RFONT_17 (17px, bold),
 *   RFONT_22 (22px, extrabold), RFONT_32 (32px, extrabold), RFONT_46 (46px, extrabold).
 *
 * Alpha quantization: v in 0..255 -> q = (v + 8) / 17, clamped to 0..15.
 * Packing: high nibble = even pixel, low nibble = odd pixel.
 */
#include <ft2build.h>
#include FT_FREETYPE_H
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>

/* ---- baking ---- */

static uint32_t next_cp(const char **p)
{
    const unsigned char *s = (const unsigned char *)*p;
    uint32_t cp;
    int n;
    if (*s < 0x80) { cp = *s; n = 1; }
    else if ((*s & 0xE0) == 0xC0) { cp = *s & 0x1F; n = 2; }
    else if ((*s & 0xF0) == 0xE0) { cp = *s & 0x0F; n = 3; }
    else if ((*s & 0xF8) == 0xF0) { cp = *s & 0x07; n = 4; }
    else { cp = '?'; n = 1; }
    for (int i = 1; i < n; i++) {
        if (s[i] == 0 || (s[i] & 0xC0) != 0x80) { cp = '?'; n = i; break; }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *p += n;
    return cp;
}

static FT_Face bake_face;
static int bake_px;
static uint32_t start_of_font;

typedef struct {
    uint32_t cp;
    int8_t w, h, left, top, adv;
    uint32_t off;
    uint8_t *data;
    uint32_t dlen, dcap;
} baked_t;

static baked_t *baked;
static uint32_t nbaked, cbaked;

static void bake_one(FT_Face face, uint32_t cp)
{
    if (FT_Load_Char(face, cp, FT_LOAD_RENDER) != 0) return;
    FT_GlyphSlot g = face->glyph;
    int w = g->bitmap.width, h = g->bitmap.rows;
    uint32_t stride = (uint32_t)(w + 1) / 2;
    uint32_t len = stride * (uint32_t)h;
    if (nbaked == cbaked) {
        cbaked = cbaked ? cbaked * 2 : 64;
        baked = realloc(baked, cbaked * sizeof(*baked));
        if (!baked) { fprintf(stderr, "oom\n"); exit(1); }
    }
    baked_t *b = &baked[nbaked++];
    b->cp = cp;
    b->w = (int8_t)w; b->h = (int8_t)h;
    b->left = (int8_t)g->bitmap_left; b->top = (int8_t)(g->bitmap_top);
    b->adv = (int8_t)(g->advance.x >> 6);
    b->off = 0;
    b->data = malloc(len ? len : 1);
    b->dlen = len; b->dcap = len;
    if (!b->data) { fprintf(stderr, "oom\n"); exit(1); }
    const uint8_t *src = g->bitmap.buffer;
    uint32_t sstride = (uint32_t)(g->bitmap.pitch < 0 ? -g->bitmap.pitch : g->bitmap.pitch);
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x += 2) {
            uint8_t v0 = src[y * sstride + x];
            uint8_t v1 = (x + 1 < w) ? src[y * sstride + x + 1] : 0;
            int q0 = (v0 + 8) / 17; if (q0 > 15) q0 = 15;
            int q1 = (v1 + 8) / 17; if (q1 > 15) q1 = 15;
            b->data[y * stride + x / 2] = (uint8_t)((q0 << 4) | q1);
        }
    }
}

static void emit_font(FILE *out, const char *name, const char *chars,
                      const uint32_t *extra, size_t nextra)
{
    /* sort codepoints */
    uint32_t *cps = malloc((strlen(chars) + nextra) * sizeof(uint32_t));
    size_t n = 0;
    for (const char *p = chars; *p;) cps[n++] = next_cp(&p);
    for (size_t i = 0; i < nextra; i++) cps[n++] = extra[i];
    for (size_t i = 1; i < n; i++) {
        uint32_t v = cps[i]; size_t j = i;
        while (j > 0 && cps[j - 1] > v) { cps[j] = cps[j - 1]; j--; }
        cps[j] = v;
    }
    /* bake */
    for (size_t i = 0; i < n; i++) {
        uint32_t start = nbaked;
        bake_one(bake_face, cps[i]);
        if (nbaked == start) { fprintf(stderr, "glyph %u missing\n", cps[i]); exit(1); }
    }
    /* offsets */
    uint32_t off = 0;
    for (uint32_t i = start_of_font; i < nbaked; i++) { baked[i].off = off; off += baked[i].dlen; }
    uint8_t *data = malloc(off ? off : 1);
    for (uint32_t i = start_of_font; i < nbaked; i++) {
        memcpy(data + baked[i].off, baked[i].data, baked[i].dlen);
        free(baked[i].data);
    }
    fprintf(out, "static const rfont_glyph_t %s_G[%zu] = {\n", name, n);
    for (size_t i = 0; i < n; i++) {
        baked_t *b = &baked[start_of_font + i];
        fprintf(out, "    {0x%04X,%d,%d,%d,%d,%d,%u},\n",
                b->cp, b->w, b->h, b->left, b->top, b->adv, b->off);
    }
    fprintf(out, "};\n");
    fprintf(out, "static const uint8_t %s_D[%u] = {\n", name, off);
    for (uint32_t i = 0; i < off; i++) {
        fprintf(out, "%u,", data[i]);
        if ((i % 24) == 23 || i + 1 == off) fprintf(out, "\n");
        else fprintf(out, " ");
    }
    fprintf(out, "};\n");
    fprintf(out, "static const rfont_t %s = { %d, %zu, %s_G, %s_D };\n\n",
            name, bake_px, n, name, name);
    free(data);
    free(cps);
}

int main(int argc, char **argv)
{
    if (argc != 5) {
        fprintf(stderr, "usage: %s <medium.ttf> <bold.ttf> <extrabold.ttf> <output.h>\n", argv[0]);
        return 1;
    }
    FT_Library lib;
    if (FT_Init_FreeType(&lib)) { fprintf(stderr, "FT_Init_FreeType failed\n"); return 1; }
    FT_Face med, bold, xbold;
    if (FT_New_Face(lib, argv[1], 0, &med)) { fprintf(stderr, "medium: %s\n", argv[1]); return 1; }
    if (FT_New_Face(lib, argv[2], 0, &bold)) { fprintf(stderr, "bold: %s\n", argv[2]); return 1; }
    if (FT_New_Face(lib, argv[3], 0, &xbold)) { fprintf(stderr, "extrabold: %s\n", argv[3]); return 1; }

    FILE *out = fopen(argv[4], "w");
    if (!out) { fprintf(stderr, "cannot open %s\n", argv[4]); return 1; }

    fprintf(out, "/* SPDX-License-Identifier: MIT */\n");
    fprintf(out, "/* Pre-baked M PLUS Rounded 1c atlases (4-bit packed alpha). Generated by tools/bake_font.c. */\n");
    fprintf(out, "#ifndef SNOWDROP_FONT_ROUNDED_H\n#define SNOWDROP_FONT_ROUNDED_H\n#include <stdint.h>\n\n");
    fprintf(out, "typedef struct { uint32_t cp; int8_t w, h, left, top, adv; uint32_t off; } rfont_glyph_t;\n");
    fprintf(out, "typedef struct { int px; uint32_t n; const rfont_glyph_t *g; const uint8_t *d; } rfont_t;\n\n");
    fprintf(out, "static uint32_t rfont_next_cp(const char **p)\n{\n");
    fprintf(out, "    const unsigned char *s = (const unsigned char *)*p;\n");
    fprintf(out, "    uint32_t cp; int n;\n");
    fprintf(out, "    if (*s < 0x80) { cp = *s; n = 1; }\n");
    fprintf(out, "    else if ((*s & 0xE0) == 0xC0) { cp = *s & 0x1F; n = 2; }\n");
    fprintf(out, "    else if ((*s & 0xF0) == 0xE0) { cp = *s & 0x0F; n = 3; }\n");
    fprintf(out, "    else if ((*s & 0xF8) == 0xF0) { cp = *s & 0x07; n = 4; }\n");
    fprintf(out, "    else { cp = '?'; n = 1; }\n");
    fprintf(out, "    for (int i = 1; i < n; i++) {\n");
    fprintf(out, "        if (s[i] == 0 || (s[i] & 0xC0) != 0x80) { cp = '?'; n = i; break; }\n");
    fprintf(out, "        cp = (cp << 6) | (s[i] & 0x3F);\n");
    fprintf(out, "    }\n");
    fprintf(out, "    *p += n;\n    return cp;\n}\n\n");
    fprintf(out, "static const rfont_glyph_t *rfont_find(const rfont_t *f, uint32_t cp)\n{\n");
    fprintf(out, "    uint32_t lo = 0, hi = f->n;\n");
    fprintf(out, "    while (lo < hi) {\n");
    fprintf(out, "        uint32_t mid = (lo + hi) / 2;\n");
    fprintf(out, "        if (f->g[mid].cp < cp) lo = mid + 1; else hi = mid;\n");
    fprintf(out, "    }\n");
    fprintf(out, "    if (lo < f->n && f->g[lo].cp == cp) return &f->g[lo];\n");
    fprintf(out, "    for (uint32_t i = 0; i < f->n; i++) if (f->g[i].cp == '?') return &f->g[i];\n");
    fprintf(out, "    for (uint32_t i = 0; i < f->n; i++) if (f->g[i].cp == ' ') return &f->g[i];\n");
    fprintf(out, "    return &f->g[0];\n}\n\n");

    static const char ascii[] =
        " !\"#$%&'()*+,-./0123456789:;<=>?"
        "@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_"
        "`abcdefghijklmnopqrstuvwxyz{|}~";
    static const uint32_t extra[] = { 0x00B7, 0x00D7, 0x2026, 0x2212, 0x2191, 0x2193, 0x2019, 0x203A };
    static const uint32_t extra32[] = { 0x00B7, 0x2212 };

    struct { const char *name; int px; FT_Face face; const char *chars; const uint32_t *ex; size_t nex; } fonts[] = {
        { "RFONT_12", 12, med,  ascii, extra, 8 },
        { "RFONT_14", 14, bold, ascii, extra, 8 },
        { "RFONT_17", 17, bold, ascii, extra, 8 },
        { "RFONT_22", 22, xbold, ascii, extra, 8 },
        { "RFONT_32", 32, xbold, " 0123456789%.+-/:GBMKs", extra32, 2 },
        { "RFONT_46", 46, xbold, " 0123456789%", NULL, 0 },
    };

    for (size_t i = 0; i < sizeof(fonts) / sizeof(fonts[0]); i++) {
        if (FT_Set_Pixel_Sizes(fonts[i].face, 0, fonts[i].px)) {
            fprintf(stderr, "FT_Set_Pixel_Sizes(%d) failed\n", fonts[i].px);
            return 1;
        }
        bake_face = fonts[i].face;
        bake_px = fonts[i].px;
        start_of_font = nbaked;
        emit_font(out, fonts[i].name, fonts[i].chars, fonts[i].ex, fonts[i].nex);
    }

    fprintf(out, "#endif /* SNOWDROP_FONT_ROUNDED_H */\n");
    fclose(out);
    FT_Done_Face(med); FT_Done_Face(bold); FT_Done_Face(xbold);
    FT_Done_FreeType(lib);
    return 0;
}
