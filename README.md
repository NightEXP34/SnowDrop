![SnowDrop Banner](assets/banner.png)

Wireless App Hub and File Drop for **FiiO Snowsky Disc (Stock OS v2.73+ and upstream `b0hemia/diskOS`)**. One MIPS32r2 binary and one release ZIP cover both operating systems. Install `.zip` applets, browse verified community repos, upload music folders, and self-update over Wi-Fi from any phone or PC browser.

## Quick Start

Download `SnowDrop-v0.1.2.zip` from [Releases](https://github.com/NightEXP34/SnowDrop/releases).

### Stock OS (v2.73+)

1. Extract `snowdrop/` to `<microSD>/apps/snowdrop/`.
2. Open **File Browser** on the Disc -> `apps/snowdrop/app.json` -> **Install** (one-time setup).
3. Launch **SnowDrop** from the Apps menu.

### diskOS (upstream `b0hemia/diskOS`)

1. Extract `snowdrop/` from the same release `.zip` into `/usr/data/apps/snowdrop/` (contains the `snowdrop` binary and `app.conf`).
2. Launch **SnowDrop** from the diskOS **Apps** menu.

SnowDrop detects diskOS at runtime from tmpfs markers (`/tmp/.diskos_ready` and `/tmp/.diskos_boot_select`, never NAND files). Installed app files stay on `<microSD>/apps/<name>/`, while managed `/usr/data/apps/<name>/app.conf` stubs are synced automatically so installed apps appear in the diskOS Apps menu. Manual user-created `app.conf` files are never overwritten or deleted. Holding Vol-Up for ~3s is diskOS's built-in force-close fallback.

Once running, the main menu provides:
- Store: install verified apps (SSH Applet, DiscTransfer, SnowBoy) or search custom GitHub repos over Wi-Fi.
- My Apps: check versions, update in-place, or remove apps from microSD.
- Drop: scan the QR code and enter the 5-digit PIN (`:7273`) to transfer files or `.zip` applets from a browser.
- Files: browse microSD folders, create directories, rename, move, or batch-delete on-device.
- Setup: switch UI style (Glacier / Frost), switch appearance (Dark / Light), or run Self-Update.

## Features

- Dual Disc UI styles: Glacier (default 2x2 card layout) and Frost (circular sector menu, droplet transfer gauge, carousel Store/My Apps, radial File Actions), each supporting Dark and icy snow-blue Light modes.
- Live Wi-Fi and battery status on the main menu. When offline, Drop and Store dim with a "No Wi-Fi" label and open a retry prompt when tapped.
- Native C HTTPS downloader (`dlopen` OpenSSL 1.1) and built-in DEFLATE/ZIP decoder with anti Zip-Slip and Zip-Bomb checks.
- Safety failsafes: duplicate app guard (`ON DISC` / `REINSTALL`), atomic `.prev` executable backup and rollback, low-battery (`<= 8%`) and low-SD (`< 16 MB`) pre-checks, transfer input lock, and SnowDrop self-protection.
- Two-way wireless transfer in the Web Files tab: pick any destination folder (or type a new subfolder like `Artist/Album`), upload multiple files or entire folders (`Choose Folder` or drag-and-drop preserving subfolder hierarchy), or download single files and multi-file `.zip` streams back to your device.
- Multi-select in both the Web Files manager and the on-device Files screen for batch download, move, or delete.
- Rotating 5-digit PIN pairing and mandatory PIN confirmation for any Web UI delete.
- Mobile-friendly Web UI usable on phones (360-430px) without desktop mode.

## Screenshots

![Glacier Theme](assets/overview-glacier-v011.png)
![Joy Theme](assets/overview-joy-v011.png)

## Security & Verified Catalog

Catalog entries are source-audited at a pinned release tag and commit; newer releases are flagged `NEW · UNAUDITED` until audited.
Full audit details and the version table live in [VERIFIED_AUDIT.md](VERIFIED_AUDIT.md).

For developers: any Snowsky Disc `.zip` already installs in SnowDrop without approval. To list your app in the built-in Verified Catalog (or request a re-check after a new release), open a [Community App submission](https://github.com/NightEXP34/SnowDrop/issues/new?template=submit-app.yml) with your public repo URL and release tag (or click **Share to Catalog** in the Web UI after testing your `.zip`), or open a Pull Request.

## Build from Source

```sh
make host     # native build
make mips     # mipsel cross-compile
make package  # package dist/SnowDrop-v0.1.2.zip
```

## License

MIT. See [LICENSE](LICENSE) and [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md).