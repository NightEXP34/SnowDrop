// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DISC_HW_STUB_H
#define DISC_HW_STUB_H

#include <stdint.h>

#define DISC_SCREEN_W 360
#define DISC_SCREEN_H 360
#define DISC_SCREEN_RADIUS 180

typedef enum {
    DISC_EVT_NONE = 0,
    DISC_EVT_TAP,
    DISC_EVT_SWIPE_LEFT,
    DISC_EVT_SWIPE_RIGHT,
    DISC_EVT_SWIPE_UP,
    DISC_EVT_SWIPE_DOWN,
    DISC_EVT_KEY_UP,
    DISC_EVT_KEY_DOWN,
    DISC_EVT_KEY_SELECT,
    DISC_EVT_KEY_BACK,
    DISC_EVT_PRESS,
    DISC_EVT_RELEASE,
    DISC_EVT_EXIT
} disc_evt_type_t;

typedef struct {
    disc_evt_type_t type;
    int x;
    int y;
} disc_input_event_t;

#ifdef TARGET_DISC

int disc_hw_init(void);
void disc_hw_shutdown(void);
int disc_hw_blit(const uint32_t *pixels_rgb32);
int disc_hw_poll_input(disc_input_event_t *out);
int disc_hw_battery_pct(void);
int disc_hw_is_charging(void);
void disc_hw_set_brightness(int pct);
int disc_hw_poll_exit(void);

#else

static inline int disc_hw_init(void) { return 0; }
static inline void disc_hw_shutdown(void) {}
static inline int disc_hw_blit(const uint32_t *pixels_rgb32) { (void)pixels_rgb32; return 0; }
static inline int disc_hw_poll_input(disc_input_event_t *out) { if (out) { out->type = DISC_EVT_NONE; out->x = 0; out->y = 0; } return 0; }
static inline int disc_hw_battery_pct(void) { return 87; }
static inline int disc_hw_is_charging(void) { return 0; }
static inline void disc_hw_set_brightness(int pct) { (void)pct; }
static inline int disc_hw_poll_exit(void) { return 0; }

#endif

#endif