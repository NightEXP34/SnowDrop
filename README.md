![SnowDrop Banner](assets/banner.png)

Wireless App Hub & File Drop for **FiiO Snowsky Disc (Stock OS v2.73+)**. Install `.zip` applets, browse verified community repos, drop music files, and self-update over Wi-Fi from any phone or PC browser.

## Quick Start

1. Download `SnowDrop-v0.1.1.zip` from [Releases](https://github.com/NightEXP34/SnowDrop/releases) and extract `snowdrop/` to `<microSD>/apps/snowdrop/`.
2. Open **File Browser** on the Disc → `apps/snowdrop/app.json` → **Install** (one-time setup).
3. Launch **SnowDrop** from the Apps menu:
   - **Store**: download verified or custom GitHub apps directly over Wi-Fi (for any new app, tap its `app.json` once in File Browser; all future updates are automatic).
   - **My Apps**: check versions, update in-place, or remove apps from microSD.
   - **Drop**: scan the QR code and enter the 5-digit PIN (`:7273`) to upload `.zip` applets or music files from a phone/PC browser.
   - **Setup**: switch themes (**Glacier** / **Joy**) or run **Self-Update**.

## Features

- Native C HTTPS downloader (`dlopen` OpenSSL 1.1) and built-in DEFLATE/ZIP decoder with anti Zip-Slip & Zip-Bomb protection.
- Safety failsafes: duplicate app guard (`ON DISC` / `REINSTALL`), atomic `.prev` executable backup & rollback, low-battery (`<= 8%`) and low-SD (`< 16 MB`) pre-checks, transfer input lock, and SnowDrop self-protection.
- Dual themes (**Glacier** dark snow-blue & **Joy** warm light), fullscreen circle-safe QR, tactile press feedback, and swipe-right back/exit.
- Automatic in-place updates and self-update directly from GitHub Releases.
- Two-way wireless transfer in the Files tab: upload to microSD or download files and folders back to your phone or PC. Single files download directly; selected files and folders stream as an uncompressed `.zip` store archive with zero extra SD usage.
- Multi-select in both the Web Files manager and the on-device FILES screen (`SELECT` mode) for batch download, move, or delete.
- Mandatory 5-digit rotating PIN confirmation for any delete triggered from the Web UI. Physical on-device deletes confirm directly on screen.

## Screenshots

![Glacier Theme](assets/overview-glacier-v011.png)
![Joy Theme](assets/overview-joy-v011.png)

## Security & Verified Catalog

Catalog entries are source-audited at a pinned release tag and commit; newer releases are flagged `NEW · UNAUDITED` until audited.
Full audit details and the version table live in [VERIFIED_AUDIT.md](VERIFIED_AUDIT.md).

**For developers:** Any Snowsky Disc `.zip` already installs in SnowDrop without approval. To list your app in the built-in Verified Catalog (or request a re-check after a new release), open a [Community App submission](https://github.com/NightEXP34/SnowDrop/issues/new?template=submit-app.yml) with your public repo URL and release tag (or click **Share to Catalog** in the Web UI after testing your `.zip`), or open a Pull Request.

## Build from Source

```sh
make host    # native build
make mips    # mipsel cross-compile
make bundle  # package dist/SnowDrop-v0.1.1.zip
```

## License

MIT. See [LICENSE](LICENSE) and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).