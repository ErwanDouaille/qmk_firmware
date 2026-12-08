// Copyright 2023 QMK
// SPDX-License-Identifier: GPL-2.0-or-later
#include <string.h>
#include "rgb_matrix_overlay.h"
#include "rgb_matrix.h"

// Two buffers, so a frame that is still being received is never drawn
static rgba_t overlay_buffer_a[RGB_MATRIX_LED_COUNT] = {0};
static rgba_t overlay_buffer_b[RGB_MATRIX_LED_COUNT] = {0};

static rgba_t* overlay_buffer_render = overlay_buffer_a;
static rgba_t* overlay_buffer_write  = overlay_buffer_b;

static bool is_enabled = false;

bool rgb_matrix_overlay_is_enabled(void) {
    return is_enabled;
}

void rgb_matrix_overlay_enable(bool enable) {
    is_enabled = enable;
    if (!enable) {
        // Clear buffers when disabling to avoid stale colors
        memset(overlay_buffer_a, 0, sizeof(overlay_buffer_a));
        memset(overlay_buffer_b, 0, sizeof(overlay_buffer_b));
    }
}

void rgb_matrix_overlay_set(uint8_t index, rgba_t color) {
    if (index >= RGB_MATRIX_LED_COUNT) return;

    overlay_buffer_write[index] = color;
}

void rgb_matrix_overlay_flush(void) {
    // Keep the finished frame in both buffers, so the next (partial) update builds on it
    memcpy(overlay_buffer_render, overlay_buffer_write, sizeof(overlay_buffer_a));

    rgba_t* buffer_tmp    = overlay_buffer_render;
    overlay_buffer_render = overlay_buffer_write;
    overlay_buffer_write  = buffer_tmp;
}

void rgb_matrix_overlay_apply(uint8_t led_min, uint8_t led_max) {
    if (!is_enabled) return;

    for (uint8_t i = led_min; i < led_max; i++) {
        rgba_t* led = &overlay_buffer_render[i];
        if (led->a) rgb_matrix_set_color(i, led->r, led->g, led->b);
    }
}
