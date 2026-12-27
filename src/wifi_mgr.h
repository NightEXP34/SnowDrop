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

#endif /* WIFI_MGR_H */