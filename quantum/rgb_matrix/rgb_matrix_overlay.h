// Copyright 2023 QMK
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "util.h" // PACKED

/**
 * A layer of per-LED colours drawn on top of the active RGB Matrix effect.
 * LEDs with a zero alpha are left untouched and keep showing the effect.
 */
typedef struct PACKED rgba_t {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} rgba_t;

/**
 * \brief Whether the overlay is currently drawn
 */
bool rgb_matrix_overlay_is_enabled(void);

/**
 * \brief Show or hide the overlay. Hiding it also clears its contents.
 */
void rgb_matrix_overlay_enable(bool enable);

/**
 * \brief Set the colour of one LED in the pending frame
 */
void rgb_matrix_overlay_set(uint8_t index, rgba_t color);

/**
 * \brief Make the pending frame the one that is drawn
 */
void rgb_matrix_overlay_flush(void);

/**
 * \brief Draw the overlay. Called by RGB Matrix before the indicator callbacks.
 */
void rgb_matrix_overlay_apply(uint8_t led_min, uint8_t led_max);
