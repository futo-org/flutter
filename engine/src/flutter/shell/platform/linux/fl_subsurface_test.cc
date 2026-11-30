// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include <wayland-client.h>

#include "gtest/gtest.h"

#include "flutter/shell/platform/linux/fl_wayland_display.h"
#include "flutter/shell/platform/linux/testing/wayland_test.h"
#include "flutter/shell/platform/linux/wayland_protocols/wayland_protocols.h"

using flutter::testing::fl_mock_wayland_free_surface;
using flutter::testing::fl_mock_wayland_get_display;
using flutter::testing::fl_mock_wayland_get_surface;
using flutter::testing::fl_mock_wayland_send_discarded;
using flutter::testing::fl_mock_wayland_send_presented;

typedef struct {
  int count;
  gint64 time_ns;
  gint64 frame_interval_ns;
} Presented;

static void presented_cb(FlSubsurface* subsurface,
                         gint64 time_ns,
                         gint64 frame_interval_ns,
                         gpointer user_data) {
  Presented* presented = static_cast<Presented*>(user_data);
  presented->count++;
  presented->time_ns = time_ns;
  presented->frame_interval_ns = frame_interval_ns;
}

class FlSubsurfaceTest : public flutter::testing::WaylandTest {
 protected:
  void SetUp() override {
    display_ = fl_wayland_display_open(fl_mock_wayland_get_display());
    ASSERT_NE(display_, nullptr);
    parent_surface_ = fl_mock_wayland_get_surface();
  }

  void TearDown() override {
    g_clear_object(&display_);
    fl_mock_wayland_free_surface(parent_surface_);
  }

  FlSubsurface* CreateSubsurface() {
    return fl_wayland_display_create_subsurface(display_, parent_surface_);
  }

 private:
  FlWaylandDisplay* display_ = nullptr;
  struct wl_surface* parent_surface_ = nullptr;
};

TEST_F(FlSubsurfaceTest, Create) {
  // A surface and a subsurface attached to the parent surface are created.
  EXPECT_CALL(wayland, CreateObject(::testing::StrEq("wl_surface")));
  EXPECT_CALL(wayland, CreateObject(::testing::StrEq("wl_subsurface")));

  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);
  EXPECT_NE(fl_subsurface_get_surface(subsurface), nullptr);
}

// Input is handled by the parent (GTK) surface, so the subsurface is given an
// empty input region to let events pass through to it.
TEST_F(FlSubsurfaceTest, EmptyInputRegion) {
  ::testing::InSequence sequence;
  EXPECT_CALL(wayland, CreateObject(::testing::StrEq("wl_region")));
  EXPECT_CALL(wayland, Request(::testing::StrEq("wl_surface"),
                               WL_SURFACE_SET_INPUT_REGION));
  EXPECT_CALL(wayland, DestroyObject(::testing::StrEq("wl_region")));

  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);
}

TEST_F(FlSubsurfaceTest, SetSync) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  EXPECT_CALL(wayland, Request(::testing::StrEq("wl_subsurface"),
                               WL_SUBSURFACE_SET_SYNC));

  fl_subsurface_set_sync(subsurface);
}

TEST_F(FlSubsurfaceTest, SetDesync) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  EXPECT_CALL(wayland, Request(::testing::StrEq("wl_subsurface"),
                               WL_SUBSURFACE_SET_DESYNC));

  fl_subsurface_set_desync(subsurface);
}

TEST_F(FlSubsurfaceTest, SetPosition) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  EXPECT_CALL(wayland, Request(::testing::StrEq("wl_subsurface"),
                               WL_SUBSURFACE_SET_POSITION))
      .Times(2);

  fl_subsurface_set_position(subsurface, 1, 2);
  fl_subsurface_set_position(subsurface, 3, 4);
}

// The Wayland objects are released when the subsurface is destroyed.
TEST_F(FlSubsurfaceTest, Destroy) {
  FlSubsurface* subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  EXPECT_CALL(wayland, DestroyObject(::testing::StrEq("wl_subsurface")));
  EXPECT_CALL(wayland, DestroyObject(::testing::StrEq("wl_surface")));

  g_object_unref(subsurface);
}

TEST_F(FlSubsurfaceTest, RequestPresentationTime) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  EXPECT_CALL(wayland, Request(::testing::StrEq("wp_presentation"),
                               WP_PRESENTATION_FEEDBACK));
  EXPECT_CALL(wayland,
              CreateObject(::testing::StrEq("wp_presentation_feedback")));

  fl_subsurface_request_presentation_time(subsurface);
}

// Only one commit is waited for at a time.
TEST_F(FlSubsurfaceTest, RequestPresentationTimeWhilePending) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  EXPECT_CALL(wayland,
              CreateObject(::testing::StrEq("wp_presentation_feedback")));

  fl_subsurface_request_presentation_time(subsurface);
  fl_subsurface_request_presentation_time(subsurface);
}

TEST_F(FlSubsurfaceTest, Presented) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);
  Presented presented = {};
  g_signal_connect(subsurface, "presented", G_CALLBACK(presented_cb),
                   &presented);

  fl_subsurface_request_presentation_time(subsurface);

  // The seconds don't fit in 32 bits, so are sent in two halves.
  uint64_t time_ns = ((G_GUINT64_CONSTANT(1) << 33) + 5) * 1000000000 + 123;
  EXPECT_CALL(wayland,
              DestroyObject(::testing::StrEq("wp_presentation_feedback")))
      .RetiresOnSaturation();
  fl_mock_wayland_send_presented(time_ns, 6944444,
                                 WP_PRESENTATION_FEEDBACK_KIND_VSYNC |
                                     WP_PRESENTATION_FEEDBACK_KIND_HW_CLOCK);

  EXPECT_EQ(presented.count, 1);
  EXPECT_EQ(presented.time_ns, static_cast<gint64>(time_ns));
  EXPECT_EQ(presented.frame_interval_ns, 6944444);

  EXPECT_CALL(wayland,
              CreateObject(::testing::StrEq("wp_presentation_feedback")));
  fl_subsurface_request_presentation_time(subsurface);
}

// Times of commits that weren't shown on a vblank can't be used to predict
// vblanks.
TEST_F(FlSubsurfaceTest, PresentedWithoutVsync) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);
  Presented presented = {};
  g_signal_connect(subsurface, "presented", G_CALLBACK(presented_cb),
                   &presented);

  fl_subsurface_request_presentation_time(subsurface);

  EXPECT_CALL(wayland,
              DestroyObject(::testing::StrEq("wp_presentation_feedback")))
      .RetiresOnSaturation();
  fl_mock_wayland_send_presented(1000000000, 6944444, 0);

  EXPECT_EQ(presented.count, 0);
}

TEST_F(FlSubsurfaceTest, Discarded) {
  g_autoptr(FlSubsurface) subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);
  Presented presented = {};
  g_signal_connect(subsurface, "presented", G_CALLBACK(presented_cb),
                   &presented);

  fl_subsurface_request_presentation_time(subsurface);

  EXPECT_CALL(wayland,
              DestroyObject(::testing::StrEq("wp_presentation_feedback")))
      .RetiresOnSaturation();
  fl_mock_wayland_send_discarded();

  EXPECT_EQ(presented.count, 0);

  EXPECT_CALL(wayland,
              CreateObject(::testing::StrEq("wp_presentation_feedback")));
  fl_subsurface_request_presentation_time(subsurface);
}

TEST_F(FlSubsurfaceTest, DestroyWithPendingPresentationTime) {
  FlSubsurface* subsurface = CreateSubsurface();
  ASSERT_NE(subsurface, nullptr);

  fl_subsurface_request_presentation_time(subsurface);

  EXPECT_CALL(wayland,
              DestroyObject(::testing::StrEq("wp_presentation_feedback")));

  g_object_unref(subsurface);
}
