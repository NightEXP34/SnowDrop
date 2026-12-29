# Third-Party Licenses

## SnowDrop

MIT License. See [LICENSE](LICENSE).

## JetBrains Mono (Glyph Bitmap)

The anti-aliased glyph bitmap in `src/font_aa.h` is rasterized from JetBrains Mono.

- Copyright: JetBrains s.r.o.
- License: SIL Open Font License 1.1
- Source: https://www.jetbrains.com/lp/mono/

## M PLUS Rounded 1c (UI Font)

The rounded UI font baked into `src/font_rounded.h` (by `tools/bake_font.c`) is rasterized from M PLUS Rounded 1c.

- Copyright: M+ FONTS PROJECT
- License: SIL Open Font License 1.1
- Source: https://fonts.google.com/specimen/M+PLUS+Rounded+1c

## OpenSSL (Runtime TLS)

`src/https_dl.c` dynamically loads the Stock OS system `libssl.so` and `libcrypto.so` via `dlopen()`. No OpenSSL binaries are bundled with SnowDrop.