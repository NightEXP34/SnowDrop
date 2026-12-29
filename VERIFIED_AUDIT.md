# SnowDrop Verified Catalog Audit

Every app in SnowDrop's built-in catalog carries a **VERIFIED** badge only after its source has been manually audited at a pinned release tag and commit. The badge is version-pinned: it applies to that exact tag, not to the repo as a whole.

Newer releases that appear after the audited tag are shown as **NEW · UNAUDITED** until someone audits them. You can still install any version from the Versions / Updates list, and you can click **Request Audit** on an unaudited release to open a pre-filled audit request issue. Custom URLs you paste yourself are always labeled **COMMUNITY / UNVERIFIED**.

## Audited Versions

| Applet | Repo | Audited Tag | Commit | Safety Findings | Caveats |
|---|---|---|---|---|---|
| SSH Applet | [linuxct/snowsky-disc-ssh-applet](https://github.com/linuxct/snowsky-disc-ssh-applet) | `v0.2.0` | `101aa41c` | Key-only Ed25519 SSH (password auth compiled out); no telemetry; no runtime firmware writes; atomic install under `/usr/data/disc-ssh/`. | Opens a root shell on port 2222 across all interfaces. |
| DiscTransfer | [JackLiu56/DiscTransfer](https://github.com/JackLiu56/DiscTransfer) | `V0.2.2` | `e12fb229` | No telemetry or HTTP; SFTP on port 2222 binds only to `wlan0`; random/bcrypt auth; strict `os.Root` + `Lstat` path jail under `/tmp/sdcard`; clean Wi-Fi teardown. | Ephemeral host key per session. |
| SnowBoy | [NightEXP34/SnowBoy](https://github.com/NightEXP34/SnowBoy) | `v0.1.1` | `3031112a` | Offline GB/GBC/GBA emulator (`gambatte` + `gpsp`, GPLv2); zero network sockets or telemetry; writes only SRAM, save states, thumbnails (`.th`), and `snowboy.cfg` inside `/ROMs/`. | Pause music before launching on diskOS to avoid ALSA contention with `mq_player`. |

## Built a Disc App?

Welcome! SnowDrop installs any `.zip` applet right away, no approval required. If you'd like your app featured in the built-in catalog, open an [Issue](https://github.com/NightEXP34/SnowDrop/issues/new?template=submit-app.yml) using the "Submit a Snowsky Disc App" form, or send a Pull Request adding your app to the catalog table above. Either way works, and your app already runs on every Disc today.