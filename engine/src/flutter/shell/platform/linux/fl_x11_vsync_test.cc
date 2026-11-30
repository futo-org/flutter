// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_x11_vsync.h"

#include "gtest/gtest.h"

#include "flutter/shell/platform/linux/testing/linux_test.h"

static constexpr gint64 kTimeoutMicroseconds = G_USEC_PER_SEC;

// gdk_display_get_default() is mocked to return a Wayland display, so the
// display manager is used to get the X11 display the tests run on.
static GdkDisplay* get_display() {
  return gdk_display_manager_get_default_display(gdk_display_manager_get());
}

static GdkWindow* create_window() {
  GdkWindowAttr attributes = {};
  attributes.window_type = GDK_WINDOW_TOPLEVEL;
  attributes.wclass = GDK_INPUT_OUTPUT;
  attributes.width = 100;
  attributes.height = 100;
  return gdk_window_new(nullptr, &attributes, 0);
}

// Records the requests completed by an FlX11Vsync, which can be completed on
// another thread.
class FlX11VsyncTest : public flutter::testing::LinuxTest {
 protected:
  FlX11VsyncTest() {
    g_mutex_init(&mutex);
    g_cond_init(&cond);
  }

  ~FlX11VsyncTest() override {
    g_cond_clear(&cond);
    g_mutex_clear(&mutex);
  }

  FlX11Vsync* CreateVsync() {
    return fl_x11_vsync_new(get_display(), vsync_cb, this);
  }

  // Waits for @count requests to have been completed.
  bool WaitForCompleted(int count) {
    gint64 end_time = g_get_monotonic_time() + kTimeoutMicroseconds;
    g_mutex_lock(&mutex);
    while (completed < count && g_cond_wait_until(&cond, &mutex, end_time)) {
    }
    bool result = completed >= count;
    g_mutex_unlock(&mutex);
    return result;
  }

  static void vsync_cb(intptr_t baton,
                       uint64_t frame_start_time_nanos,
                       uint64_t frame_target_time_nanos,
                       gpointer user_data) {
    FlX11VsyncTest* self = static_cast<FlX11VsyncTest*>(user_data);
    g_mutex_lock(&self->mutex);
    self->completed++;
    self->last_baton = baton;
    self->last_start = frame_start_time_nanos;
    self->last_target = frame_target_time_nanos;
    g_cond_signal(&self->cond);
    g_mutex_unlock(&self->mutex);
  }

  GMutex mutex;
  GCond cond;
  int completed = 0;
  intptr_t last_baton = 0;
  uint64_t last_start = 0;
  uint64_t last_target = 0;
};

TEST_F(FlX11VsyncTest, NotX11) {
  // The mocked default display is a Wayland display.
  g_autoptr(FlX11Vsync) vsync =
      fl_x11_vsync_new(gdk_display_get_default(), vsync_cb, this);
  EXPECT_EQ(vsync, nullptr);
}

TEST_F(FlX11VsyncTest, Wait) {
  g_autoptr(FlX11Vsync) vsync = CreateVsync();
  ASSERT_NE(vsync, nullptr);

  uint64_t now = g_get_monotonic_time() * 1000;
  fl_vsync_wait(FL_VSYNC(vsync), 1);
  ASSERT_TRUE(WaitForCompleted(1));

  EXPECT_EQ(last_baton, 1);
  EXPECT_GT(last_target, last_start);
  EXPECT_GT(last_start + kTimeoutMicroseconds * 1000, now);
  EXPECT_LT(last_start, now + kTimeoutMicroseconds * 1000);
}

TEST_F(FlX11VsyncTest, FramesAdvance) {
  g_autoptr(FlX11Vsync) vsync = CreateVsync();
  ASSERT_NE(vsync, nullptr);

  fl_vsync_wait(FL_VSYNC(vsync), 1);
  ASSERT_TRUE(WaitForCompleted(1));
  uint64_t first_start = last_start;

  // The engine only waits for the next frame once the previous one has
  // started.
  gint64 delay_us =
      static_cast<gint64>(first_start / 1000) - g_get_monotonic_time();
  if (delay_us > 0) {
    g_usleep(delay_us);
  }

  fl_vsync_wait(FL_VSYNC(vsync), 2);
  ASSERT_TRUE(WaitForCompleted(2));
  EXPECT_EQ(last_baton, 2);
  EXPECT_GT(last_start, first_start);
}

// The window isn't mapped, so vblanks aren't reported for it in time and the
// frame is started anyway.
TEST_F(FlX11VsyncTest, WaitForUnmappedWindow) {
  g_autoptr(FlX11Vsync) vsync = CreateVsync();
  ASSERT_NE(vsync, nullptr);
  GdkWindow* window = create_window();

  fl_vsync_set_window(FL_VSYNC(vsync), window);
  fl_vsync_wait(FL_VSYNC(vsync), 1);
  EXPECT_TRUE(WaitForCompleted(1));

  gdk_window_destroy(window);
}

// Frames are timed to the screen once the window is destroyed.
TEST_F(FlX11VsyncTest, WaitForDestroyedWindow) {
  g_autoptr(FlX11Vsync) vsync = CreateVsync();
  ASSERT_NE(vsync, nullptr);
  GdkWindow* window = create_window();

  fl_vsync_set_window(FL_VSYNC(vsync), window);
  gdk_window_destroy(window);
  gdk_display_sync(get_display());

  fl_vsync_wait(FL_VSYNC(vsync), 1);
  ASSERT_TRUE(WaitForCompleted(1));
  fl_vsync_wait(FL_VSYNC(vsync), 2);
  EXPECT_TRUE(WaitForCompleted(2));
}

// The engine has to get pending requests back before it shuts down.
TEST_F(FlX11VsyncTest, StopCompletesPendingRequest) {
  g_autoptr(FlX11Vsync) vsync = CreateVsync();
  ASSERT_NE(vsync, nullptr);

  fl_vsync_wait(FL_VSYNC(vsync), 1);
  fl_vsync_stop(FL_VSYNC(vsync));

  g_mutex_lock(&mutex);
  EXPECT_EQ(completed, 1);
  EXPECT_EQ(last_baton, 1);
  g_mutex_unlock(&mutex);
}

TEST_F(FlX11VsyncTest, WaitAfterStop) {
  g_autoptr(FlX11Vsync) vsync = CreateVsync();
  ASSERT_NE(vsync, nullptr);

  fl_vsync_stop(FL_VSYNC(vsync));
  fl_vsync_wait(FL_VSYNC(vsync), 1);

  g_mutex_lock(&mutex);
  EXPECT_EQ(completed, 1);
  g_mutex_unlock(&mutex);
}
