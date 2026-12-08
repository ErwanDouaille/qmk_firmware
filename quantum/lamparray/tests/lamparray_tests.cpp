// Copyright 2024 QMK
// SPDX-License-Identifier: GPL-2.0-or-later

#include <cstring>
#include <vector>
#include "gtest/gtest.h"

extern "C" {
#include "lamparray.h"
#include "lamparray_surface.h"
#include "action_layer.h"

void set_time(uint32_t t);
void advance_time(uint32_t ms);
}

#ifndef LAMPARRAY_HOST_TIMEOUT_MS
#    define LAMPARRAY_HOST_TIMEOUT_MS 0
#endif

//****************************************************************************
// Lighting backend and keymap, as seen by the feature

namespace {
struct Surface {
    bool         enabled         = false;
    int          enable_calls    = 0;
    int          finished_frames = 0;
    lamp_state_t lamps[LAMPARRAY_LAMP_COUNT];
    bool         written[LAMPARRAY_LAMP_COUNT];
    int          out_of_range_writes = 0;

    Surface() {
        memset(lamps, 0, sizeof(lamps));
        memset(written, 0, sizeof(written));
    }
};

Surface surface;
int     out_of_range_lookups = 0;
} // namespace

extern "C" {
layer_state_t default_layer_state = 0;

uint16_t keycode_at_keymap_location(uint8_t layer_num, uint8_t row, uint8_t column) {
    return 0;
}

void lamparray_surface_enable(bool enable) {
    surface.enabled = enable;
    surface.enable_calls++;
    if (!enable) {
        memset(surface.written, 0, sizeof(surface.written));
    }
}

void lamparray_surface_set_item(uint16_t index, lamp_state_t color) {
    if (index >= LAMPARRAY_LAMP_COUNT) {
        surface.out_of_range_writes++;
        return;
    }
    surface.lamps[index]   = color;
    surface.written[index] = true;
}

void lamparray_surface_update_finished(void) {
    surface.finished_frames++;
}

void lamparray_get_lamp_impl(uint16_t lamp_id, lamparray_attributes_response_t* data) {
    if (lamp_id >= LAMPARRAY_LAMP_COUNT) {
        out_of_range_lookups++;
        return;
    }
    data->position.x = lamp_id * 1000;
    data->position.y = 0;
    data->position.z = 0;
    data->purposes   = LAMP_PURPOSE_CONTROL;
}

uint8_t lamparray_get_lamp_binding_impl(uint16_t lamp_id) {
    return 0x04 + lamp_id; // KC_A onwards
}
}

//****************************************************************************
// Host side helpers

namespace {
const lamp_state_t RED   = {255, 0, 0, 1};
const lamp_state_t GREEN = {0, 255, 0, 1};
const lamp_state_t BLUE  = {0, 0, 255, 1};

void host_control(bool autonomous) {
    universal_lamparray_response_t report = {};
    report.report_id                      = LAMPARRAY_REPORT_ID_CONTROL;
    report.autonomous                     = autonomous ? 1 : 0;
    lamparray_queue_request(&report);
}

void host_range(uint16_t start, uint16_t end, lamp_state_t color, bool complete = true) {
    universal_lamparray_response_t report = {};
    report.report_id                      = LAMPARRAY_REPORT_ID_RANGE_UPDATE;
    report.range_update.flags             = complete ? LAMP_UPDATE_FLAG_COMPLETE : 0;
    report.range_update.start             = start;
    report.range_update.end               = end;
    report.range_update.color             = color;
    lamparray_queue_request(&report);
}

void host_multi(const std::vector<uint16_t>& ids, lamp_state_t color, bool complete = true, int count_override = -1) {
    universal_lamparray_response_t report = {};
    report.report_id                      = LAMPARRAY_REPORT_ID_MULTI_UPDATE;
    report.multi_update.flags             = complete ? LAMP_UPDATE_FLAG_COMPLETE : 0;
    report.multi_update.count             = count_override >= 0 ? count_override : ids.size();
    for (size_t i = 0; i < ids.size() && i < LAMP_MULTI_UPDATE_LAMP_COUNT; i++) {
        report.multi_update.ids[i]    = ids[i];
        report.multi_update.colors[i] = color;
    }
    lamparray_queue_request(&report);
}

bool same_color(lamp_state_t a, lamp_state_t b) {
    return a.red == b.red && a.green == b.green && a.blue == b.blue && a.intensity == b.intensity;
}

struct usb_device_state usb_state(usb_configure_state_t state) {
    struct usb_device_state result = {};
    result.configure_state         = state;
    return result;
}
} // namespace

class LampArrayTest : public ::testing::Test {
   protected:
    void SetUp() override {
        set_time(0);

        // Return the feature to its power on state
        host_control(true);
        lamparray_task();
        lamparray_set_attributes_response(0);
        lamparray_init();
        advance_time(60 * 1000); // long after that request for autonomous mode

        surface              = Surface();
        out_of_range_lookups = 0;
    }
};

//****************************************************************************
// Attributes

TEST_F(LampArrayTest, ReportsDeviceAttributes) {
    lamparray_attributes_t attributes = {};
    lamparray_get_attributes(&attributes);

    EXPECT_EQ(attributes.lamp_count, LAMPARRAY_LAMP_COUNT);
    EXPECT_EQ(attributes.bounds.width, 160000u);
    EXPECT_EQ(attributes.bounds.height, 40000u);
    EXPECT_EQ(attributes.kind, (uint32_t)LAMPARRAY_KIND_KEYBOARD);
    EXPECT_EQ(attributes.update_interval, 10000u);
}

TEST_F(LampArrayTest, LampAttributesAdvanceAndWrapAround) {
    lamparray_set_attributes_response(LAMPARRAY_LAMP_COUNT - 2);

    lamparray_attributes_response_t response = {};
    lamparray_get_attributes_response(&response);
    EXPECT_EQ(response.lamp_id, LAMPARRAY_LAMP_COUNT - 2);
    EXPECT_EQ(response.input_binding, 0x04 + LAMPARRAY_LAMP_COUNT - 2);
    EXPECT_EQ(response.position.x, (LAMPARRAY_LAMP_COUNT - 2) * 1000);
    EXPECT_EQ(response.is_programmable, 1);

    lamparray_get_attributes_response(&response);
    EXPECT_EQ(response.lamp_id, LAMPARRAY_LAMP_COUNT - 1);

    lamparray_get_attributes_response(&response);
    EXPECT_EQ(response.lamp_id, 0);
}

TEST_F(LampArrayTest, OutOfRangeLampAttributesRequestIsTreatedAsFirstLamp) {
    lamparray_set_attributes_response(LAMPARRAY_LAMP_COUNT);

    lamparray_attributes_response_t response = {};
    lamparray_get_attributes_response(&response);
    EXPECT_EQ(response.lamp_id, 0);
    EXPECT_EQ(response.input_binding, 0x04);

    lamparray_set_attributes_response(0xFFFF);
    lamparray_get_attributes_response(&response);
    EXPECT_EQ(response.lamp_id, 0);

    EXPECT_EQ(out_of_range_lookups, 0);
}

//****************************************************************************
// Control and updates

TEST_F(LampArrayTest, StartsAutonomous) {
    EXPECT_FALSE(lamparray_is_host_controlled());
    EXPECT_FALSE(surface.enabled);
}

TEST_F(LampArrayTest, UpdateWithoutControlRequestTakesControl) {
    host_range(0, LAMPARRAY_LAMP_COUNT - 1, RED);
    lamparray_task();

    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);
    EXPECT_TRUE(same_color(surface.lamps[0], RED));
    EXPECT_EQ(surface.finished_frames, 1);
}

// e.g. a second application handed control back while the first keeps sending frames
TEST_F(LampArrayTest, UpdateAfterAutonomousRequestTakesControlAgain) {
    host_control(false);
    host_range(0, 3, RED);
    host_control(true);
    lamparray_task();
    ASSERT_FALSE(lamparray_is_host_controlled());

    advance_time(5000);
    host_multi({0, 1}, GREEN);
    lamparray_task();

    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);
    EXPECT_TRUE(same_color(surface.lamps[0], GREEN));
}

// Windows still delivers frames that were on their way when it hands control back
TEST_F(LampArrayTest, UpdatesRightAfterAutonomousRequestAreIgnored) {
    host_control(false);
    host_range(0, 3, RED);
    host_control(true);
    host_range(0, 3, GREEN);
    lamparray_task();

    advance_time(500);
    host_multi({0, 1}, GREEN);
    lamparray_task();

    EXPECT_FALSE(lamparray_is_host_controlled());
    EXPECT_FALSE(surface.enabled);
    EXPECT_FALSE(surface.written[0]);
}

TEST_F(LampArrayTest, HostTakesAndReturnsControl) {
    host_control(false);
    lamparray_task();
    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);

    host_control(true);
    lamparray_task();
    EXPECT_FALSE(lamparray_is_host_controlled());
    EXPECT_FALSE(surface.enabled);
}

TEST_F(LampArrayTest, RangeUpdateSetsEveryLampInRange) {
    host_control(false);
    host_range(2, 5, GREEN);
    lamparray_task();

    for (int i = 0; i < LAMPARRAY_LAMP_COUNT; i++) {
        EXPECT_EQ(surface.written[i], i >= 2 && i <= 5) << "lamp " << i;
    }
    EXPECT_TRUE(same_color(surface.lamps[2], GREEN));
    EXPECT_TRUE(same_color(surface.lamps[5], GREEN));
    EXPECT_EQ(surface.finished_frames, 1);
}

TEST_F(LampArrayTest, FrameIsOnlyFinishedByTheCompleteFlag) {
    host_control(false);
    host_range(0, 3, RED, false);
    lamparray_task();
    EXPECT_TRUE(surface.written[0]);
    EXPECT_EQ(surface.finished_frames, 0);

    host_range(4, 7, RED, true);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 1);
}

// A host that is behind on its frames may never send the complete flag
TEST_F(LampArrayTest, UpdatesWithoutCompleteFlagAreShownAfterAWhile) {
    host_control(false);
    host_range(0, 3, RED, false);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 0);

    // a steady stream, none of it flagged complete
    for (int i = 0; i < 30; i++) {
        advance_time(10);
        host_multi({0, 1}, GREEN, false);
        lamparray_task();
    }
    EXPECT_EQ(surface.finished_frames, 1);

    // the updates that arrived since are shown in turn
    advance_time(1000);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 2);

    // and then nothing more, until there is something new to show
    advance_time(1000);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 2);
}

TEST_F(LampArrayTest, CompleteFramesAreNotShownEarly) {
    host_control(false);
    host_range(0, 3, RED, false);
    lamparray_task();
    advance_time(50);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 0);

    host_range(4, 7, RED, true);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 1);

    advance_time(1000);
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 1);
}

TEST_F(LampArrayTest, OutOfRangeRangeUpdateIsIgnored) {
    host_control(false);
    host_range(0, LAMPARRAY_LAMP_COUNT, RED);
    host_range(LAMPARRAY_LAMP_COUNT, LAMPARRAY_LAMP_COUNT + 4, RED);
    lamparray_task();

    EXPECT_FALSE(surface.written[0]);
    EXPECT_EQ(surface.out_of_range_writes, 0);
    EXPECT_EQ(surface.finished_frames, 0);
}

TEST_F(LampArrayTest, MultiUpdateSetsListedLampsAndSkipsInvalidOnes) {
    host_control(false);
    host_multi({1, 200, 7}, BLUE);
    lamparray_task();

    EXPECT_TRUE(surface.written[1]);
    EXPECT_TRUE(surface.written[7]);
    EXPECT_FALSE(surface.written[0]);
    EXPECT_TRUE(same_color(surface.lamps[7], BLUE));
    EXPECT_EQ(surface.out_of_range_writes, 0);
    EXPECT_EQ(surface.finished_frames, 1);
}

TEST_F(LampArrayTest, MultiUpdateWithTooManyLampsIsIgnored) {
    host_control(false);
    host_multi({1, 2, 3}, BLUE, true, LAMP_MULTI_UPDATE_LAMP_COUNT + 1);
    lamparray_task();

    EXPECT_FALSE(surface.written[1]);
    EXPECT_EQ(surface.finished_frames, 0);
}

//****************************************************************************
// Queue

TEST_F(LampArrayTest, FullQueueStillFinishesTheFrame) {
    host_control(false);
    lamparray_task();

    // one more than fits, the last one carrying the complete flag
    for (int i = 0; i < LAMPARRAY_REQUEST_QUEUE_SIZE; i++) {
        host_range(i, i, RED, false);
    }
    host_range(10, 10, RED, true);
    lamparray_task();

    EXPECT_TRUE(surface.written[0]);
    EXPECT_TRUE(surface.written[LAMPARRAY_REQUEST_QUEUE_SIZE - 1]);
    EXPECT_FALSE(surface.written[10]); // its colour did not fit
    EXPECT_EQ(surface.finished_frames, 1);

    // and nothing is left over for the next run
    lamparray_task();
    EXPECT_EQ(surface.finished_frames, 1);
}

TEST_F(LampArrayTest, FullQueueStillAppliesAControlRequest) {
    host_control(false);
    lamparray_task();

    for (int i = 0; i < LAMPARRAY_REQUEST_QUEUE_SIZE; i++) {
        host_range(i, i, RED, false);
    }
    host_control(true);
    lamparray_task();

    EXPECT_FALSE(lamparray_is_host_controlled());
    EXPECT_FALSE(surface.enabled);
}

//****************************************************************************
// Losing the host

TEST_F(LampArrayTest, UsbResetReturnsControlToTheKeyboard) {
    host_control(false);
    host_range(0, 3, RED);
    lamparray_task();
    ASSERT_TRUE(lamparray_is_host_controlled());

    lamparray_notify_usb_device_state_change(usb_state(USB_DEVICE_STATE_INIT));
    lamparray_task();
    EXPECT_FALSE(lamparray_is_host_controlled());
    EXPECT_FALSE(surface.enabled);

    // and the colours of the old host are gone
    EXPECT_FALSE(surface.written[0]);
}

TEST_F(LampArrayTest, UsbSuspendKeepsHostControl) {
    host_control(false);
    lamparray_task();

    lamparray_notify_usb_device_state_change(usb_state(USB_DEVICE_STATE_SUSPEND));
    lamparray_notify_usb_device_state_change(usb_state(USB_DEVICE_STATE_CONFIGURED));
    lamparray_task();

    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);
}

TEST_F(LampArrayTest, ControlRequestAfterUsbResetIsNotUndone) {
    host_control(false);
    lamparray_task();

    lamparray_notify_usb_device_state_change(usb_state(USB_DEVICE_STATE_INIT));
    host_control(false);
    lamparray_task();

    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);
}

#if LAMPARRAY_HOST_TIMEOUT_MS > 0
TEST_F(LampArrayTest, WatchdogRevertsToAutonomousAndNextUpdateResumes) {
    host_control(false);
    host_range(0, 3, RED);
    lamparray_task();

    advance_time(LAMPARRAY_HOST_TIMEOUT_MS + 1);
    lamparray_task();
    EXPECT_FALSE(lamparray_is_host_controlled());
    EXPECT_FALSE(surface.enabled);

    // the host does not know, and keeps sending updates without a control request
    host_range(0, 3, GREEN);
    lamparray_task();
    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);
    EXPECT_TRUE(same_color(surface.lamps[0], GREEN));
}

TEST_F(LampArrayTest, WatchdogDoesNotFireWhileUpdatesKeepComing) {
    host_control(false);
    lamparray_task();

    for (int i = 0; i < 5; i++) {
        advance_time(LAMPARRAY_HOST_TIMEOUT_MS - 1);
        host_range(0, 3, RED);
        lamparray_task();
    }
    EXPECT_TRUE(lamparray_is_host_controlled());
}

#else
TEST_F(LampArrayTest, HostColoursAreHeldWithoutFurtherUpdates) {
    host_control(false);
    host_range(0, 3, RED);
    lamparray_task();

    advance_time(24 * 60 * 60 * 1000);
    lamparray_task();

    EXPECT_TRUE(lamparray_is_host_controlled());
    EXPECT_TRUE(surface.enabled);
}
#endif
