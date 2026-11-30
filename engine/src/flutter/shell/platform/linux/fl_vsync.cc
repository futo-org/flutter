// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_vsync.h"

static constexpr gint64 kNanosecondsPerSecond = 1000000000;
static constexpr gint64 kDefaultFrameIntervalNanoseconds =
    kNanosecondsPerSecond / 60;

typedef struct {
  FlVsyncCallback callback;
  gpointer callback_data;

  GMutex mutex;
  gint64 vblank_time_ns;
  gint64 frame_interval_ns;
  gint64 last_frame_start_time_ns;
  gint64 last_frame_target_time_ns;
} FlVsyncPrivate;

G_DEFINE_TYPE_WITH_PRIVATE(FlVsync, fl_vsync, G_TYPE_OBJECT)

static gint64 get_time_ns() {
  return g_get_monotonic_time() * 1000;
}

// Aligning the timer to a vblank or a new refresh rate can move the next vblank
// before the start or target time of a frame that has already been given out.
static void start_frame(FlVsyncPrivate* priv,
                        intptr_t baton,
                        gint64 frame_start_time_ns,
                        gint64 frame_interval_ns) {
  g_mutex_lock(&priv->mutex);
  frame_start_time_ns =
      MAX(frame_start_time_ns, priv->last_frame_start_time_ns);
  gint64 frame_target_time_ns = MAX(frame_start_time_ns + frame_interval_ns,
                                    priv->last_frame_target_time_ns);
  priv->last_frame_start_time_ns = frame_start_time_ns;
  priv->last_frame_target_time_ns = frame_target_time_ns;
  g_mutex_unlock(&priv->mutex);

  priv->callback(baton, frame_start_time_ns, frame_target_time_ns,
                 priv->callback_data);
}

static void fl_vsync_real_set_window(FlVsync* self, GdkWindow* window) {
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  GdkMonitor* monitor =
      gdk_display_get_monitor_at_window(gdk_window_get_display(window), window);
  int refresh_rate_mhz =
      monitor != nullptr ? gdk_monitor_get_refresh_rate(monitor) : 0;
  if (refresh_rate_mhz <= 0) {
    return;
  }

  g_mutex_lock(&priv->mutex);
  priv->frame_interval_ns = kNanosecondsPerSecond * 1000 / refresh_rate_mhz;
  g_mutex_unlock(&priv->mutex);
}

static void fl_vsync_real_wait(FlVsync* self, intptr_t baton) {
  fl_vsync_complete_on_timer(self, baton);
}

static void fl_vsync_real_stop(FlVsync* self) {}

static void fl_vsync_finalize(GObject* object) {
  FlVsyncPrivate* priv = static_cast<FlVsyncPrivate*>(
      fl_vsync_get_instance_private(FL_VSYNC(object)));

  g_mutex_clear(&priv->mutex);

  G_OBJECT_CLASS(fl_vsync_parent_class)->finalize(object);
}

static void fl_vsync_class_init(FlVsyncClass* klass) {
  G_OBJECT_CLASS(klass)->finalize = fl_vsync_finalize;

  klass->set_window = fl_vsync_real_set_window;
  klass->wait = fl_vsync_real_wait;
  klass->stop = fl_vsync_real_stop;
}

static void fl_vsync_init(FlVsync* self) {
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  g_mutex_init(&priv->mutex);
  priv->vblank_time_ns = get_time_ns();
  priv->frame_interval_ns = kDefaultFrameIntervalNanoseconds;
}

FlVsync* fl_vsync_new(FlVsyncCallback callback, gpointer user_data) {
  FlVsync* self = FL_VSYNC(g_object_new(fl_vsync_get_type(), nullptr));
  fl_vsync_set_callback(self, callback, user_data);
  return self;
}

void fl_vsync_set_callback(FlVsync* self,
                           FlVsyncCallback callback,
                           gpointer user_data) {
  g_return_if_fail(FL_IS_VSYNC(self));
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  priv->callback = callback;
  priv->callback_data = user_data;
}

void fl_vsync_set_window(FlVsync* self, GdkWindow* window) {
  g_return_if_fail(FL_IS_VSYNC(self));
  g_return_if_fail(GDK_IS_WINDOW(window));

  if (gdk_window_get_window_type(window) == GDK_WINDOW_OFFSCREEN) {
    return;
  }

  FL_VSYNC_GET_CLASS(self)->set_window(self, window);
}

void fl_vsync_wait(FlVsync* self, intptr_t baton) {
  g_return_if_fail(FL_IS_VSYNC(self));
  g_return_if_fail(baton != 0);

  FL_VSYNC_GET_CLASS(self)->wait(self, baton);
}

void fl_vsync_stop(FlVsync* self) {
  g_return_if_fail(FL_IS_VSYNC(self));

  FL_VSYNC_GET_CLASS(self)->stop(self);
}

void fl_vsync_notify_vblank(FlVsync* self,
                            gint64 time_ns,
                            gint64 frame_interval_ns) {
  g_return_if_fail(FL_IS_VSYNC(self));
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  g_mutex_lock(&priv->mutex);
  priv->vblank_time_ns = time_ns;
  if (frame_interval_ns > 0) {
    priv->frame_interval_ns = frame_interval_ns;
  }
  g_mutex_unlock(&priv->mutex);
}

gint64 fl_vsync_get_frame_interval(FlVsync* self) {
  g_return_val_if_fail(FL_IS_VSYNC(self), kDefaultFrameIntervalNanoseconds);
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  g_mutex_lock(&priv->mutex);
  gint64 frame_interval_ns = priv->frame_interval_ns;
  g_mutex_unlock(&priv->mutex);

  return frame_interval_ns;
}

void fl_vsync_complete(FlVsync* self,
                       intptr_t baton,
                       gint64 frame_start_time_ns) {
  g_return_if_fail(FL_IS_VSYNC(self));
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  start_frame(priv, baton, frame_start_time_ns,
              fl_vsync_get_frame_interval(self));
}

void fl_vsync_complete_on_timer(FlVsync* self, intptr_t baton) {
  g_return_if_fail(FL_IS_VSYNC(self));
  FlVsyncPrivate* priv =
      static_cast<FlVsyncPrivate*>(fl_vsync_get_instance_private(self));

  g_mutex_lock(&priv->mutex);
  gint64 vblank_time_ns = priv->vblank_time_ns;
  gint64 frame_interval_ns = priv->frame_interval_ns;
  g_mutex_unlock(&priv->mutex);

  gint64 elapsed_ns = get_time_ns() - vblank_time_ns;
  gint64 frames = elapsed_ns / frame_interval_ns;
  if (frames * frame_interval_ns > elapsed_ns) {
    frames--;
  }
  start_frame(priv, baton, vblank_time_ns + (frames + 1) * frame_interval_ns,
              frame_interval_ns);
}
