// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_vsync.h"

#include "gtest/gtest.h"

static constexpr gint64 kFrameIntervalNanoseconds = 10000000;
static constexpr gint64 kHourNanoseconds = G_GINT64_CONSTANT(3600000000000);

typedef struct {
  int count;
  intptr_t baton;
  gint64 start;
  gint64 target;
} Completed;

static void vsync_cb(intptr_t baton,
                     uint64_t frame_start_time_nanos,
                     uint64_t frame_target_time_nanos,
                     gpointer user_data) {
  Completed* completed = static_cast<Completed*>(user_data);
  completed->count++;
  completed->baton = baton;
  completed->start = frame_start_time_nanos;
  completed->target = frame_target_time_nanos;
}

static gint64 get_time_ns() {
  return g_get_monotonic_time() * 1000;
}

TEST(FlVsyncTest, Wait) {
  Completed completed = {};
  g_autoptr(FlVsync) vsync = fl_vsync_new(vsync_cb, &completed);
  gint64 frame_interval_ns = fl_vsync_get_frame_interval(vsync);

  gint64 before = get_time_ns();
  fl_vsync_wait(vsync, 1);
  gint64 after = get_time_ns();

  EXPECT_EQ(completed.count, 1);
  EXPECT_EQ(completed.baton, 1);
  EXPECT_GT(completed.start, before);
  EXPECT_LE(completed.start, after + frame_interval_ns);
  EXPECT_EQ(completed.target, completed.start + frame_interval_ns);
}

TEST(FlVsyncTest, AlignedToVblank) {
  Completed completed = {};
  g_autoptr(FlVsync) vsync = fl_vsync_new(vsync_cb, &completed);

  gint64 vblank = get_time_ns() - 3 * kFrameIntervalNanoseconds - 1234;
  fl_vsync_notify_vblank(vsync, vblank, kFrameIntervalNanoseconds);

  gint64 before = get_time_ns();
  fl_vsync_wait(vsync, 1);
  gint64 after = get_time_ns();

  EXPECT_EQ(completed.count, 1);
  EXPECT_EQ((completed.start - vblank) % kFrameIntervalNanoseconds, 0);
  EXPECT_GT(completed.start, before);
  EXPECT_LE(completed.start, after + kFrameIntervalNanoseconds);
  EXPECT_EQ(completed.target, completed.start + kFrameIntervalNanoseconds);
}

// A vblank time later than now, e.g. a prediction, still gives the next vblank
// after now.
TEST(FlVsyncTest, AlignedToFutureVblank) {
  Completed completed = {};
  g_autoptr(FlVsync) vsync = fl_vsync_new(vsync_cb, &completed);

  gint64 vblank = get_time_ns() + 5 * kFrameIntervalNanoseconds / 2;
  fl_vsync_notify_vblank(vsync, vblank, kFrameIntervalNanoseconds);

  gint64 before = get_time_ns();
  fl_vsync_wait(vsync, 1);
  gint64 after = get_time_ns();

  EXPECT_EQ((vblank - completed.start) % kFrameIntervalNanoseconds, 0);
  EXPECT_GT(completed.start, before);
  EXPECT_LE(completed.start, after + kFrameIntervalNanoseconds);
}

TEST(FlVsyncTest, VblankWithUnknownFrameInterval) {
  Completed completed = {};
  g_autoptr(FlVsync) vsync = fl_vsync_new(vsync_cb, &completed);

  gint64 vblank = get_time_ns();
  fl_vsync_notify_vblank(vsync, vblank, kFrameIntervalNanoseconds);
  fl_vsync_notify_vblank(vsync, vblank + 1234, 0);
  EXPECT_EQ(fl_vsync_get_frame_interval(vsync), kFrameIntervalNanoseconds);

  fl_vsync_wait(vsync, 1);
  EXPECT_EQ((completed.start - vblank - 1234) % kFrameIntervalNanoseconds, 0);
}

// The engine waits for the next frame once the previous one has started, which
// can be on the same microsecond as the vblank it started on.
TEST(FlVsyncTest, WaitOnVblank) {
  Completed completed = {};
  g_autoptr(FlVsync) vsync = fl_vsync_new(vsync_cb, &completed);

  gint64 vblank = get_time_ns();
  fl_vsync_notify_vblank(vsync, vblank, kHourNanoseconds);
  fl_vsync_wait(vsync, 1);

  EXPECT_EQ(completed.start, vblank + kHourNanoseconds);
}

TEST(FlVsyncTest, WaitAfterStop) {
  Completed completed = {};
  g_autoptr(FlVsync) vsync = fl_vsync_new(vsync_cb, &completed);

  fl_vsync_stop(vsync);
  fl_vsync_wait(vsync, 1);

  EXPECT_EQ(completed.count, 1);
}
