#include "wifi_mgr.h"

#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/types.h>
#include <unistd.h>

int wifi_get_ip(char *out, size_t cap)
{
    struct ifaddrs *ifas = NULL;
    struct ifaddrs *ifa;
    char fallback[64];
    int found = -1;

    if (!out || cap == 0)
        return -1;
    snprintf(fallback, sizeof(fallback), "0.0.0.0");

    if (getifaddrs(&ifas) != 0) {
        snprintf(out, cap, "%s", fallback);
        return -1;
    }

    /* Pass 1: prefer wlan0. Pass 2: any non-loopback AF_INET UP address. */
    for (int pass = 0; pass < 2 && found != 0; pass++) {
        for (ifa = ifas; ifa; ifa = ifa->ifa_next) {
            if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET)
                continue;
            if (!(ifa->ifa_flags & IFF_UP))
                continue;
            if (pass == 0) {
                if (strcmp(ifa->ifa_name, "wlan0") != 0)
                    continue;
            } else {
                if (strcmp(ifa->ifa_name, "lo") == 0)
                    continue;
            }
            struct sockaddr_in *sin = (struct sockaddr_in *)ifa->ifa_addr;
            if (sin->sin_addr.s_addr == 0)
                continue;
            char buf[INET_ADDRSTRLEN];
            if (inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                snprintf(out, cap, "%s", buf);
                found = 0;
                break;
            }
        }
    }

    freeifaddrs(ifas);
    if (found != 0)
        snprintf(out, cap, "%s", fallback);
    return found;
}

int wifi_ensure_up(void)
{
#ifdef TARGET_DISC
    char ip[64];
    if (wifi_get_ip(ip, sizeof(ip)) == 0)
        return 0;
    system("rfkill unblock wifi 2>/dev/null");
    system("ifconfig wlan0 up 2>/dev/null");
    if (system("pidof wpa_supplicant >/dev/null 2>&1") != 0) {
        static const char *cfgs[] = {
            "/usr/data/fiio/wpa_supplicant.conf",
            "/usr/data/wpa_supplicant.conf",
            "/etc/wpa_supplicant.conf",
            "/data/wpa_supplicant.conf",
            "/tmp/wpa_supplicant.conf"
        };
        for (size_t i = 0; i < sizeof(cfgs) / sizeof(cfgs[0]); i++) {
            if (access(cfgs[i], R_OK) == 0) {
                char cmd[128];
                snprintf(cmd, sizeof(cmd),
                         "wpa_supplicant -B -i wlan0 -c %s 2>/dev/null",
                         cfgs[i]);
                system(cmd);
                break;
            }
        }
    }
    if (system("pidof udhcpc >/dev/null 2>&1") != 0)
        system("udhcpc -i wlan0 -b -t 5 -T 2 2>/dev/null");
    return wifi_get_ip(ip, sizeof(ip));
#else
    return 0;
#endif
}

int sd_detect_root(const char *override_path, char *out, size_t cap)
{
    static const char *candidates[] = { "/tmp/sdcard", "/mnt/sd_0" };
    struct stat st;

    if (!out || cap == 0)
        return -1;

    if (override_path && override_path[0]) {
        if (stat(override_path, &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(out, cap, "%s", override_path);
            return 0;
        }
        return -1;
    }

    for (size_t i = 0; i < sizeof(candidates) / sizeof(candidates[0]); i++) {
        if (stat(candidates[i], &st) == 0 && S_ISDIR(st.st_mode)) {
            snprintf(out, cap, "%s", candidates[i]);
            return 0;
        }
    }
    return -1;
}

void sd_get_space(const char *sd_root, uint64_t *free_bytes, uint64_t *total_bytes)
{
    struct statvfs svfs;

    if (!sd_root || (!free_bytes && !total_bytes))
        return;
    if (statvfs(sd_root, &svfs) != 0)
        return;

    if (free_bytes)
        *free_bytes = (uint64_t)svfs.f_bavail * svfs.f_frsize;
    if (total_bytes)
        *total_bytes = (uint64_t)svfs.f_blocks * svfs.f_frsize;
}