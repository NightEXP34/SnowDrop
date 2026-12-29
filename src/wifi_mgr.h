#ifndef WIFI_MGR_H
#define WIFI_MGR_H

#include <stddef.h>
#include <stdint.h>

/* Fills out with an IPv4 dotted string. Returns 0 on success, -1 if no
 * address was found (out is set to "0.0.0.0" in that case). */
int wifi_get_ip(char *out, size_t cap);

/* Best-effort bring-up of the wireless interface. Returns 0 when a link
 * address is available afterwards. */
int wifi_ensure_up(void);

/* Resolves the SD card root. Checks override_path first (when non-NULL and
 * non-empty), then /tmp/sdcard, then /mnt/sd_0. Returns 0 and writes the
 * chosen path into out, or -1 when nothing valid exists. */
int sd_detect_root(const char *override_path, char *out, size_t cap);

/* Free/total bytes on the filesystem holding sd_root. NULL arguments are
 * ignored; values are left untouched when sd_root cannot be stat'd. */
void sd_get_space(const char *sd_root, uint64_t *free_bytes, uint64_t *total_bytes);

/* Runtime OS detection for the diskOS Hybrid Bridge.
 * mode: -1 auto-detect, 0 force stockOS, 1 force diskOS. */
void os_set_diskos_override(int mode);

/* Overrides the diskOS apps directory. NULL/empty resets to "/usr/data/apps". */
void os_set_diskos_apps_dir(const char *dir);

/* Current diskOS apps directory (never NULL). */
const char *os_get_diskos_apps_dir(void);

/* 1 when running on diskOS, 0 on stockOS. Never inspects /usr/data. */
int os_is_diskos(void);

#endif /* WIFI_MGR_H */