// Copyright 2024 QMK
// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

// USB name and version of this build. Bump the version whenever the USB
// interfaces change, so Windows does not reuse what it knows about the old one.
#undef PRODUCT
#define PRODUCT "Erwan Keyboard"
#undef DEVICE_VER
#define DEVICE_VER 0x0005

// Lamps per update report, in blocks of 8. Fewer, bigger reports mean fewer USB requests
// per frame. 7 blocks = 56 lamps, 2 reports per frame: accepted by Windows 11 and measured
// at about 20 complete frames per second behind two USB hubs. 1 block (8 lamps, 13 reports
// per frame) also works; 13 blocks (all 98 lamps in one report) made Windows stop listing
// the keyboard under Dynamic Lighting.
#define LAMPARRAY_MULTI_UPDATE_BLOCKS 7

// Minimum time between two frames the host is told to respect, in microseconds.
// It has to cover the time a frame takes to transfer. Behind the USB hubs, with 8 lamps
// per report, a frame is 13 reports of about 6 ms (78 ms): 100000 (10 frames per second)
// worked well. Asking for 60 frames per second (16667) was tried there: Windows then
// sends flat out, completes about one frame per second, and the keyboard shows partly
// refreshed frames. 50000 (20 frames per second) goes with the 56-lamp experiment above.
#define LAMPARRAY_UPDATE_INTERVAL 50000

// Debug: lets the host read back what it has sent (see lamparray.c)
#define LAMPARRAY_DEBUG_STATS

// Debounce: press registers immediately, 5ms defer on release only
#define DEBOUNCE 5

// No delay on tap-hold tap output (eager debounce makes this safe)
// keyboard.json defines this as 10 — override it here
#undef TAP_CODE_DELAY
#define TAP_CODE_DELAY 0

// Always-on NKRO (safe for direct USB on Windows)
#define NKRO_DEFAULT_ON true

// RGB Matrix: full brightness allowed, current limited at driver level
#define RGB_MATRIX_MAXIMUM_BRIGHTNESS 255
#define AW20216S_GLOBAL_CURRENT_MAX   150

// Default: solid red
#define RGB_MATRIX_DEFAULT_MODE RGB_MATRIX_SOLID_COLOR
#define RGB_MATRIX_DEFAULT_HUE  0
#define RGB_MATRIX_DEFAULT_SAT  255
#define RGB_MATRIX_DEFAULT_VAL  255
#define RGB_MATRIX_DEFAULT_SPD  128

// Turn off LEDs after 5 minutes idle, and when PC suspends USB
#define RGB_MATRIX_TIMEOUT 300000
#define RGB_MATRIX_SLEEP

// Physical dimensions of the GMMK Pro Rev1 ANSI (75% keyboard) in micrometers
// Used by the LampArray feature for Windows Dynamic Lighting
// Width: ~356mm, Height: ~133mm, Depth: 30mm
#define ESTIMATED_KEYBOARD_WIDTH  356000
#define ESTIMATED_KEYBOARD_HEIGHT 133000
#define LAMPARRAY_DEPTH           30000
