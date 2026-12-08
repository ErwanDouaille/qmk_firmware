// Copyright 2024 QMK
// SPDX-License-Identifier: GPL-2.0-or-later
#include <string.h> // for memcpy
#include "lamparray.h"
#include "timer.h"
#include "lamparray_surface.h"
#include "keycodes.h"
#include "keymap_introspection.h"
#include "action_layer.h"
#include "atomic_util.h"

#ifdef RGB_MATRIX_ENABLE
#    include "rgb_matrix.h"
#    define LAMPARRAY_RED_LEVELS 255
#    define LAMPARRAY_GREEN_LEVELS 255
#    define LAMPARRAY_BLUE_LEVELS 255
#    define LAMPARRAY_INTENSITY_LEVELS 1
#    define LAMPARRAY_LAMP_COUNT RGB_MATRIX_LED_COUNT
// Minimum time between two frames, in microseconds. This has to cover the time it
// takes the host to transfer a frame, not just the time it takes to draw one.
#    ifndef LAMPARRAY_UPDATE_INTERVAL
#        define LAMPARRAY_UPDATE_INTERVAL (RGB_MATRIX_LED_FLUSH_LIMIT * 1000)
#    endif
#endif

//****************************************************************************
// utils

/**
 * \brief Query a HID usage for a given location
 */
uint8_t lamparray_binding_at_keymap_location(uint8_t row, uint8_t col) {
    uint16_t keycode = keycode_at_keymap_location(get_highest_layer(default_layer_state), row, col);
    (void)keycode;
#if LAMPARRAY_KIND == LAMPARRAY_KIND_KEYBOARD
    // Basic QMK keycodes currently map directly to Keyboard UsagePage
    if (IS_BASIC_KEYCODE(keycode) || IS_MODIFIER_KEYCODE(keycode)) {
        return keycode;
    }
#elif LAMPARRAY_KIND == LAMPARRAY_KIND_MOUSE
    if ((keycode) >= KC_MS_BTN1 && (keycode) <= KC_MS_BTN5) {
        return keycode - KC_MS_BTN1 + 1;
    }
#endif
    return 0;
}

//****************************************************************************
// cache

static uint8_t input_binding_cache[LAMPARRAY_LAMP_COUNT];

void lamparray_update_cache(void) {
    for (uint8_t lamp_id = 0; lamp_id < LAMPARRAY_LAMP_COUNT; lamp_id++) {
        input_binding_cache[lamp_id] = lamparray_get_lamp_binding_impl(lamp_id);
    }
}

uint8_t lamparray_get_lamp_binding(uint16_t lamp_id) {
    return input_binding_cache[lamp_id];
}

//****************************************************************************
// queue

// Sized to hold a few frames worth of requests, whatever the size of a request
#ifndef LAMPARRAY_REQUEST_QUEUE_SIZE
#    if LAMPARRAY_MULTI_UPDATE_BLOCKS > 8
#        define LAMPARRAY_REQUEST_QUEUE_SIZE 4
#    elif LAMPARRAY_MULTI_UPDATE_BLOCKS > 2
#        define LAMPARRAY_REQUEST_QUEUE_SIZE 8
#    else
#        define LAMPARRAY_REQUEST_QUEUE_SIZE 32
#    endif
#endif

// Debug only: counts what the host sends. Read back by requesting the attributes of
// lamp 0xFFFF, the next LampAttributesResponseReport then carries the counters.
#ifdef LAMPARRAY_DEBUG_STATS
static struct {
    uint16_t control_host;
    uint16_t control_autonomous;
    uint32_t range_updates;
    uint32_t multi_updates;
    uint32_t completed_frames;
    uint8_t  dropped;
    uint8_t  usb_resets;
    uint8_t  last_multi_count;
    uint8_t  max_multi_count;
    uint32_t forced_flushes;
} stats;

// Sequence of what happened, consecutive events of the same kind merged into one entry.
// Read back, newest first, by requesting the attributes of lamps 0xFFE0 onwards.
#    define STATS_EVENT_CONTROL_HOST 0
#    define STATS_EVENT_CONTROL_AUTONOMOUS 1
#    define STATS_EVENT_UPDATES 2
#    define STATS_EVENT_UPDATES_IGNORED 3
#    define STATS_EVENT_USB_RESET 4
#    define STATS_EVENT_WATCHDOG 5
#    define STATS_EVENT_FORCED_FLUSH 6
#    define STATS_EVENT_FRAME_COMPLETE 7
#    define STATS_LOG_SIZE 24
#    define STATS_PAGE_SUMMARY 0xFFFF
#    define STATS_PAGE_LOG 0xFFE0
#    define STATS_PAGE_EXTRA 0xFFDF
static struct {
    uint8_t  type;
    uint32_t count;
    uint32_t first;
    uint32_t last;
} stats_log[STATS_LOG_SIZE];
static uint8_t  stats_log_head  = 0; // next entry to write
static uint8_t  stats_log_count = 0;
static uint16_t volatile stats_page = 0;

static void stats_event(uint8_t type) {
    uint32_t now = timer_read32();
    if (stats_log_count > 0) {
        uint8_t newest = (stats_log_head + STATS_LOG_SIZE - 1) % STATS_LOG_SIZE;
        if (stats_log[newest].type == type) {
            stats_log[newest].count++;
            stats_log[newest].last = now;
            return;
        }
    }
    stats_log[stats_log_head].type  = type;
    stats_log[stats_log_head].count = 1;
    stats_log[stats_log_head].first = now;
    stats_log[stats_log_head].last  = now;
    stats_log_head                  = (stats_log_head + 1) % STATS_LOG_SIZE;
    if (stats_log_count < STATS_LOG_SIZE) stats_log_count++;
}
#    define STATS(code) \
        do {            \
            code;       \
        } while (0)
#else
#    define STATS(code)
#endif

// request_queue is filled from the USB ISR, work_queue is only touched by the main loop
static universal_lamparray_response_t request_queue[LAMPARRAY_REQUEST_QUEUE_SIZE] = {0};
static universal_lamparray_response_t work_queue[LAMPARRAY_REQUEST_QUEUE_SIZE]    = {0};
static volatile uint8_t               queue_size                                  = 0;

// What must survive a full queue: the colours of a dropped update are lost,
// but the frame still has to be shown and a mode change still has to happen.
#define OVERFLOW_CONTROL_NONE 0xFF
static volatile bool    overflow_complete = false;
static volatile uint8_t overflow_control  = OVERFLOW_CONTROL_NONE;

/**
 * \brief Queue a host request for processing in the main loop.
 *
 * Must be called with interrupts masked (e.g. from the USB ISR with the system locked).
 */
void lamparray_queue_request(universal_lamparray_response_t* report) {
    if (queue_size >= LAMPARRAY_REQUEST_QUEUE_SIZE) {
        STATS(if (stats.dropped < 0xFF) stats.dropped++);
        switch (report->report_id) {
            case LAMPARRAY_REPORT_ID_RANGE_UPDATE:
                if (report->range_update.flags & LAMP_UPDATE_FLAG_COMPLETE) overflow_complete = true;
                break;
            case LAMPARRAY_REPORT_ID_MULTI_UPDATE:
                if (report->multi_update.flags & LAMP_UPDATE_FLAG_COMPLETE) overflow_complete = true;
                break;
            case LAMPARRAY_REPORT_ID_CONTROL:
                overflow_control  = !!report->autonomous;
                overflow_complete = false;
                break;
        }
        return;
    }
    universal_lamparray_response_t* target = &request_queue[queue_size++];
    memcpy(target, report, sizeof(universal_lamparray_response_t));
}

static void lamparray_host_control_request(uint8_t autonomous);

// A frame is shown when the host flags it complete. A host that produces frames
// faster than they can be transferred may never do so (Windows only flags a
// frame once it has caught up), which would leave the lamps frozen. Updates
// that have been waiting this long are shown anyway.
#ifndef LAMPARRAY_INCOMPLETE_FRAME_TIMEOUT_MS
#    define LAMPARRAY_INCOMPLETE_FRAME_TIMEOUT_MS 200
#endif

static bool     frame_pending       = false;
static uint32_t frame_pending_since = 0;

static void lamparray_frame_updated(bool complete) {
    if (complete) {
        frame_pending = false;
        lamparray_surface_update_finished();
    } else if (!frame_pending) {
        frame_pending       = true;
        frame_pending_since = timer_read32();
    }
}

void lamparray_handle_queue(void) {
    if (queue_size == 0) {
        return;
    }

    // Move pending requests out of the ISR-owned queue with interrupts masked,
    // so the USB ISR can neither overwrite an entry being processed nor have
    // an entry discarded by the reset of queue_size.
    uint8_t count    = 0;
    bool    complete = false;
    uint8_t control  = OVERFLOW_CONTROL_NONE;
    ATOMIC_BLOCK_FORCEON {
        count = queue_size;
        memcpy(work_queue, request_queue, count * sizeof(universal_lamparray_response_t));
        queue_size = 0;

        complete          = overflow_complete;
        control           = overflow_control;
        overflow_complete = false;
        overflow_control  = OVERFLOW_CONTROL_NONE;
    }

    for (uint8_t id = 0; id < count; id++) {
        universal_lamparray_response_t* report = &work_queue[id];
        switch (report->report_id) {
            case LAMPARRAY_REPORT_ID_RANGE_UPDATE:
                STATS(stats.range_updates++);
                STATS(if (report->range_update.flags & LAMP_UPDATE_FLAG_COMPLETE) stats.completed_frames++);
                lamparray_set_range(&report->range_update);
                break;
            case LAMPARRAY_REPORT_ID_MULTI_UPDATE:
                STATS(stats.multi_updates++);
                STATS(if (report->multi_update.flags & LAMP_UPDATE_FLAG_COMPLETE) stats.completed_frames++);
                STATS(stats.last_multi_count = report->multi_update.count);
                STATS(if (report->multi_update.count > stats.max_multi_count) stats.max_multi_count = report->multi_update.count);
                lamparray_set_items(&report->multi_update);
                break;
            case LAMPARRAY_REPORT_ID_CONTROL:
                STATS(if (report->autonomous) stats.control_autonomous++; else stats.control_host++);
                STATS(stats_event(report->autonomous ? STATS_EVENT_CONTROL_AUTONOMOUS : STATS_EVENT_CONTROL_HOST));
                lamparray_host_control_request(report->autonomous);
                break;
        }
    }

    // Requests that did not fit in the queue arrived after everything in it
    if (control != OVERFLOW_CONTROL_NONE) {
        lamparray_host_control_request(control);
    }
    if (complete && lamparray_is_host_controlled()) {
        lamparray_frame_updated(true);
    }
}

//****************************************************************************
// impl

static uint16_t cur_lamp_id      = 0;
static bool     is_autonomous    = true;
static uint32_t last_update_time = 0;

// Set from the USB ISR when the bus is reset or the device is deconfigured
static volatile bool usb_connection_lost = false;

// Optional watchdog: show the keyboard's own lighting again after this long
// without a host update. Disabled by default, as a host showing a static
// colour has no reason to keep sending updates.
#ifndef LAMPARRAY_HOST_TIMEOUT_MS
#    define LAMPARRAY_HOST_TIMEOUT_MS 0
#endif

bool lamparray_is_host_controlled(void) {
    return !is_autonomous;
}

void lamparray_notify_usb_device_state_change(struct usb_device_state usb_device_state) {
    // The host that was in control is gone, show the keyboard's own lighting until the next one takes over
    if (usb_device_state.configure_state == USB_DEVICE_STATE_NO_INIT || usb_device_state.configure_state == USB_DEVICE_STATE_INIT) {
        usb_connection_lost = true;
    }
}

// How long lamp updates are ignored after the host asked for autonomous mode.
// Windows still delivers updates that were already on their way when it hands
// control back; showing them would leave the keyboard frozen on that frame.
#ifndef LAMPARRAY_AUTONOMOUS_GRACE_MS
#    define LAMPARRAY_AUTONOMOUS_GRACE_MS 2000
#endif

static bool     autonomous_requested    = false;
static uint32_t autonomous_request_time = 0;

/**
 * \brief Note a host update, and decide whether it is shown.
 *
 * Strictly, updates are meant to be ignored in autonomous mode. In practice a host
 * can be left believing it is in control when it is not (another application handed
 * control back, or the watchdog fired), and would then be ignored until the keyboard
 * is replugged. A host that keeps sending lamp updates wants them shown, so let it
 * take control - except right after it asked for autonomous mode itself.
 */
static bool lamparray_note_update(void) {
    if (is_autonomous) {
        if (autonomous_requested && timer_elapsed32(autonomous_request_time) < LAMPARRAY_AUTONOMOUS_GRACE_MS) {
            STATS(stats_event(STATS_EVENT_UPDATES_IGNORED));
            return false;
        }
        is_autonomous = false;
        lamparray_surface_enable(true);
    }
    STATS(stats_event(STATS_EVENT_UPDATES));
    last_update_time = timer_read32();
    return true;
}

/**
 * \brief A LampArrayControlReport from the host, as opposed to the keyboard taking control back
 */
static void lamparray_host_control_request(uint8_t autonomous) {
    autonomous_requested    = !!autonomous;
    autonomous_request_time = timer_read32();
    lamparray_set_control_response(autonomous);
}

void lamparray_get_attributes(lamparray_attributes_t* data) {
    data->lamp_count      = LAMPARRAY_LAMP_COUNT;
    data->update_interval = LAMPARRAY_UPDATE_INTERVAL;
    data->kind            = LAMPARRAY_KIND;
    data->bounds.width    = LAMPARRAY_WIDTH;
    data->bounds.height   = LAMPARRAY_HEIGHT;
    data->bounds.depth    = LAMPARRAY_DEPTH;
}

void lamparray_get_attributes_response(lamparray_attributes_response_t* data) {
#ifdef LAMPARRAY_DEBUG_STATS
    uint16_t page = stats_page;
    stats_page    = 0;
    if (page >= STATS_PAGE_LOG && page < STATS_PAGE_LOG + STATS_LOG_SIZE) {
        // one log entry, page 0 being the newest
        uint8_t back = page - STATS_PAGE_LOG;
        data->lamp_id = page;
        if (back >= stats_log_count) {
            data->update_latency = 0xFF; // no such entry
            return;
        }
        uint8_t index        = (stats_log_head + STATS_LOG_SIZE - 1 - back) % STATS_LOG_SIZE;
        data->position.x     = stats_log[index].first;
        data->position.y     = stats_log[index].last;
        data->position.z     = stats_log[index].count;
        data->update_latency = stats_log[index].type;
        data->purposes       = timer_read32();
        return;
    }
    if (page == STATS_PAGE_EXTRA) {
        data->lamp_id    = page;
        data->position.x = stats.forced_flushes;
        data->position.y = LAMPARRAY_UPDATE_INTERVAL;
        return;
    }
    if (page == STATS_PAGE_SUMMARY) {
        uint32_t age = timer_elapsed32(last_update_time);

        data->lamp_id          = 0xFFFF;
        data->position.x       = ((uint32_t)stats.control_host << 16) | stats.control_autonomous;
        data->position.y       = stats.range_updates;
        data->position.z       = stats.multi_updates;
        data->update_latency   = stats.completed_frames;
        data->purposes         = age > INT32_MAX ? INT32_MAX : age;
        data->levels.red       = is_autonomous;
        data->levels.green     = stats.dropped;
        data->levels.blue      = stats.usb_resets;
        data->levels.intensity = LAMP_MULTI_UPDATE_LAMP_COUNT;
        data->is_programmable  = stats.last_multi_count;
        data->input_binding    = stats.max_multi_count;
        return;
    }
#endif
    if (cur_lamp_id >= LAMPARRAY_LAMP_COUNT) cur_lamp_id = 0;

    data->lamp_id         = cur_lamp_id;
    data->update_latency  = 1000;
    data->is_programmable = 1;
    data->input_binding   = lamparray_get_lamp_binding(cur_lamp_id);

    data->levels.red       = LAMPARRAY_RED_LEVELS;
    data->levels.green     = LAMPARRAY_GREEN_LEVELS;
    data->levels.blue      = LAMPARRAY_BLUE_LEVELS;
    data->levels.intensity = LAMPARRAY_INTENSITY_LEVELS;

    lamparray_get_lamp_impl(cur_lamp_id, data);

    // Automatic address pointer incrementing - 26.8.1 LampAttributesRequestReport
    cur_lamp_id++;
    if (cur_lamp_id >= LAMPARRAY_LAMP_COUNT) cur_lamp_id = 0;
}

void lamparray_set_attributes_response(uint16_t lamp_id) {
#ifdef LAMPARRAY_DEBUG_STATS
    if (lamp_id >= STATS_PAGE_EXTRA) stats_page = lamp_id;
#endif
    // 26.8.1 LampAttributesRequestReport - an out of range LampId is treated as 0
    cur_lamp_id = (lamp_id < LAMPARRAY_LAMP_COUNT) ? lamp_id : 0;
}

void lamparray_set_control_response(uint8_t autonomous) {
    is_autonomous    = !!autonomous;
    last_update_time = timer_read32();
    frame_pending    = false;

    lamparray_surface_enable(!autonomous);
}

void lamparray_set_range(lamparray_range_update_t* data) {
    if (!lamparray_note_update()) {
        return;
    }

    if ((data->start >= LAMPARRAY_LAMP_COUNT) || (data->end >= LAMPARRAY_LAMP_COUNT)) {
        return;
    }

    for (uint16_t index = data->start; index <= data->end; index++) {
        lamparray_surface_set_item(index, data->color);
    }

    lamparray_frame_updated(data->flags & LAMP_UPDATE_FLAG_COMPLETE);
}

void lamparray_set_items(lamparray_multi_update_t* data) {
    if (!lamparray_note_update()) {
        return;
    }

    if (data->count > LAMP_MULTI_UPDATE_LAMP_COUNT) {
        return;
    }

    for (uint8_t i = 0; i < data->count; i++) {
        if (data->ids[i] >= LAMPARRAY_LAMP_COUNT) {
            continue;
        }
        lamparray_surface_set_item(data->ids[i], data->colors[i]);
    }

    lamparray_frame_updated(data->flags & LAMP_UPDATE_FLAG_COMPLETE);
}

//****************************************************************************
// feature hooks

void lamparray_init(void) {
    lamparray_update_cache();
}

void lamparray_task(void) {
    // Handled before the queue, so a request from the new host is not undone
    if (usb_connection_lost) {
        usb_connection_lost = false;
        STATS(if (stats.usb_resets < 0xFF) stats.usb_resets++);
        STATS(stats_event(STATS_EVENT_USB_RESET));
        autonomous_requested = false;
        if (!is_autonomous) {
            lamparray_set_control_response(1);
        }
    }

    lamparray_handle_queue();

    // Show updates the host never flagged as a complete frame
    if (!is_autonomous && frame_pending && timer_elapsed32(frame_pending_since) > LAMPARRAY_INCOMPLETE_FRAME_TIMEOUT_MS) {
        STATS(stats.forced_flushes++);
        lamparray_frame_updated(true);
    }

    // Optional watchdog: if host stops sending updates, revert to autonomous mode
#if LAMPARRAY_HOST_TIMEOUT_MS > 0
    if (!is_autonomous && timer_elapsed32(last_update_time) > LAMPARRAY_HOST_TIMEOUT_MS) {
        STATS(stats_event(STATS_EVENT_WATCHDOG));
        autonomous_requested = false;
        lamparray_set_control_response(1); // the next host update takes control again
    }
#endif
}
