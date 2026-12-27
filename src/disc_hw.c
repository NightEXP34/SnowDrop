// SPDX-License-Identifier: GPL-3.0-or-later
// FiiO Snowsky Disc (Stock OS v2.73, Ingenic X2000) hardware backend.
#ifdef TARGET_DISC

#include "disc_hw_stub.h"

#include <fcntl.h>
#include <glob.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static int fb_fd = -1;
static void *fb_mem = NULL;
static size_t fb_len = 0;
static struct fb_var_screeninfo original_vinfo;
static struct fb_var_screeninfo vinfo;
static struct fb_fix_screeninfo finfo;
static int double_buf = 0;
static int cur_page = 0;

static int touch_fd = -1;
static int key_fds[4];
static int key_fd_count = 0;

/* Touch gesture state. */
static int touch_pressed = 0;
static int touch_need_start = 0;
static int start_x, start_y;
static int cur_x, cur_y;

static int read_int_file(const char *path, long *out)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return -1;
    long v;
    int n = fscanf(f, "%ld", &v);
    fclose(f);
    if (n != 1)
        return -1;
    *out = v;
    return 0;
}

int disc_hw_init(void)
{
    fb_fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
    if (fb_fd < 0)
        return -1;

    if (ioctl(fb_fd, FBIOGET_VSCREENINFO, &original_vinfo) != 0) {
        close(fb_fd);
        fb_fd = -1;
        return -1;
    }
    vinfo = original_vinfo;
    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &finfo) != 0) {
        close(fb_fd);
        fb_fd = -1;
        return -1;
    }

    if (vinfo.xres != 360 || vinfo.yres != 360 || vinfo.bits_per_pixel != 32) {
        close(fb_fd);
        fb_fd = -1;
        return -1;
    }

    double_buf = (vinfo.yres_virtual >= 720);

    fb_len = finfo.smem_len;
    fb_mem = mmap(NULL, fb_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb_mem == MAP_FAILED) {
        fb_mem = NULL;
        close(fb_fd);
        fb_fd = -1;
        return -1;
    }

    /* Input devices. */
    glob_t g;
    if (glob("/dev/input/event*", 0, NULL, &g) == 0) {
        for (size_t i = 0; i < g.gl_pathc; i++) {
            char name[64];
            int fd = open(g.gl_pathv[i], O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (fd < 0)
                continue;
            if (ioctl(fd, EVIOCGNAME(sizeof(name) - 1), name) < 0) {
                close(fd);
                continue;
            }
            name[sizeof(name) - 1] = '\0';
            if (strcmp(name, "cst816t") == 0) {
                if (touch_fd >= 0)
                    close(touch_fd);
                touch_fd = fd;
            } else if (key_fd_count < 4) {
                key_fds[key_fd_count++] = fd;
            } else {
                close(fd);
            }
        }
        globfree(&g);
    }

    return 0;
}

int disc_hw_blit(const uint32_t *pixels_rgb32)
{
    if (fb_fd < 0 || !fb_mem || !pixels_rgb32)
        return -1;

    int page = double_buf ? (1 - cur_page) : 0;
    int y_base = page * 360;
    size_t stride = finfo.line_length / 4;
    uint32_t *dst = (uint32_t *)fb_mem;

    /* Panel is mounted rotated 180 degrees. */
    for (int y = 0; y < 360; y++) {
        for (int x = 0; x < 360; x++) {
            dst[(y_base + (359 - y)) * stride + (359 - x)] =
                pixels_rgb32[y * 360 + x] | 0xFF000000u;
        }
    }

    if (double_buf) {
        vinfo.yoffset = page * 360;
        ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
        cur_page = page;
    }
    return 0;
}

static int poll_key_fd(int fd, disc_input_event_t *out)
{
    struct input_event ev;
    while (read(fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type != EV_KEY || ev.value != 1)
            continue;
        switch (ev.code) {
        case KEY_VOLUMEUP:
        case KEY_UP:
            out->type = DISC_EVT_KEY_UP;
            return 1;
        case KEY_VOLUMEDOWN:
        case KEY_DOWN:
            out->type = DISC_EVT_KEY_DOWN;
            return 1;
        case KEY_PLAYPAUSE:
        case KEY_ENTER:
        case KEY_OK:
            out->type = DISC_EVT_KEY_SELECT;
            return 1;
        case KEY_BACK:
        case KEY_ESC:
            out->type = DISC_EVT_KEY_BACK;
            return 1;
        default:
            break;
        }
    }
    return 0;
}

int disc_hw_poll_input(disc_input_event_t *out)
{
    if (!out)
        return 0;
    out->type = DISC_EVT_NONE;
    out->x = 0;
    out->y = 0;

    if (touch_fd >= 0) {
        struct input_event ev;
        while (read(touch_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
            if (ev.type == EV_ABS) {
                switch (ev.code) {
                case ABS_X:
                case ABS_MT_POSITION_X: {
                    int v = 359 - ev.value;
                    if (v < 0) v = 0;
                    if (v > 359) v = 359;
                    cur_x = v;
                    break;
                }
                case ABS_Y:
                case ABS_MT_POSITION_Y: {
                    int v = 359 - ev.value;
                    if (v < 0) v = 0;
                    if (v > 359) v = 359;
                    cur_y = v;
                    break;
                }
                case ABS_MT_TRACKING_ID:
                    if (ev.value >= 0) {
                        touch_pressed = 1;
                        touch_need_start = 1;
                    } else if (touch_pressed) {
                        touch_pressed = 0;
                        int dx = cur_x - start_x;
                        int dy = cur_y - start_y;
                        if (dx < 0) dx = -dx;
                        if (dy < 0) dy = -dy;
                        if (dx >= 45 || dy >= 45) {
                            if (dx >= dy)
                                out->type = (cur_x - start_x > 0) ? DISC_EVT_SWIPE_RIGHT : DISC_EVT_SWIPE_LEFT;
                            else
                                out->type = (cur_y - start_y > 0) ? DISC_EVT_SWIPE_DOWN : DISC_EVT_SWIPE_UP;
                        } else {
                            out->type = DISC_EVT_TAP;
                            out->x = cur_x;
                            out->y = cur_y;
                        }
                        return 1;
                    }
                    break;
                default:
                    break;
                }
            } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
                if (ev.value == 1) {
                    touch_pressed = 1;
                    touch_need_start = 1;
                } else if (ev.value == 0 && touch_pressed) {
                    touch_pressed = 0;
                    int dx = cur_x - start_x;
                    int dy = cur_y - start_y;
                    if (dx < 0) dx = -dx;
                    if (dy < 0) dy = -dy;
                    if (dx >= 45 || dy >= 45) {
                        if (dx >= dy)
                            out->type = (cur_x - start_x > 0) ? DISC_EVT_SWIPE_RIGHT : DISC_EVT_SWIPE_LEFT;
                        else
                            out->type = (cur_y - start_y > 0) ? DISC_EVT_SWIPE_DOWN : DISC_EVT_SWIPE_UP;
                    } else {
                        out->type = DISC_EVT_TAP;
                        out->x = cur_x;
                        out->y = cur_y;
                    }
                    return 1;
                }
            } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                if (touch_pressed && touch_need_start) {
                    start_x = cur_x;
                    start_y = cur_y;
                    touch_need_start = 0;
                    out->type = DISC_EVT_PRESS;
                    out->x = cur_x;
                    out->y = cur_y;
                    return 1;
                }
            }
        }
    }

    for (int i = 0; i < key_fd_count; i++) {
        if (poll_key_fd(key_fds[i], out))
            return 1;
    }

    return 0;
}

int disc_hw_battery_pct(void)
{
    long v;
    if (read_int_file("/sys/class/power_supply/cw221X-bat/capacity", &v) != 0)
        return -1;
    if (v < 0) v = 0;
    if (v > 100) v = 100;
    return (int)v;
}

int disc_hw_is_charging(void)
{
    long v;
    if (read_int_file("/sys/class/power_supply/cw221X-bat/current_now", &v) != 0)
        return 0;
    return v > 0 ? 1 : 0;
}

void disc_hw_set_brightness(int pct)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    FILE *f = fopen("/sys/class/backlight/backlight/brightness", "w");
    if (!f)
        return;
    fprintf(f, "%d", pct * 255 / 100);
    fclose(f);
}

int disc_hw_poll_exit(void)
{
    return 0;
}

void disc_hw_shutdown(void)
{
    if (fb_fd >= 0) {
        ioctl(fb_fd, FBIOPAN_DISPLAY, &original_vinfo);
    }
    if (fb_mem && fb_mem != MAP_FAILED) {
        munmap(fb_mem, fb_len);
        fb_mem = NULL;
    }
    if (fb_fd >= 0) {
        close(fb_fd);
        fb_fd = -1;
    }
    if (touch_fd >= 0) {
        close(touch_fd);
        touch_fd = -1;
    }
    for (int i = 0; i < key_fd_count; i++) {
        close(key_fds[i]);
        key_fds[i] = -1;
    }
    key_fd_count = 0;
}

#else

int disc_hw_unused;

#endif