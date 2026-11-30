// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_subsurface.h"

#include <wayland-client.h>

#include "flutter/shell/platform/linux/wayland_protocols/wayland_protocols.h"

static constexpr gint64 kNanosecondsPerSecond = 1000000000;

struct _FlSubsurface {
  GObject parent_instance;

  // Surface backing the subsurface and the subsurface itself.
  struct wl_surface* surface;
  struct wl_subsurface* subsurface;

  struct wp_presentation* presentation;
  GMutex feedback_mutex;
  struct wp_presentation_feedback* feedback;
};

enum { SIGNAL_PRESENTED, LAST_SIGNAL };

static guint fl_subsurface_signals[LAST_SIGNAL];

G_DEFINE_TYPE(FlSubsurface, fl_subsurface, G_TYPE_OBJECT)

static void clear_feedback(FlSubsurface* self) {
  g_mutex_lock(&self->feedback_mutex);
  g_clear_pointer(&self->feedback, wp_presentation_feedback_destroy);
  g_mutex_unlock(&self->feedback_mutex);
}

static void feedback_sync_output(void* data,
                                 struct wp_presentation_feedback* feedback,
                                 struct wl_output* output) {}

static void feedback_presented(void* data,
                               struct wp_presentation_feedback* feedback,
                               uint32_t tv_sec_hi,
                               uint32_t tv_sec_lo,
                               uint32_t tv_nsec,
                               uint32_t refresh,
                               uint32_t seq_hi,
                               uint32_t seq_lo,
                               uint32_t flags) {
  FlSubsurface* self = FL_SUBSURFACE(data);

  clear_feedback(self);

  if ((flags & WP_PRESENTATION_FEEDBACK_KIND_VSYNC) == 0) {
    return;
  }

  gint64 seconds = (static_cast<gint64>(tv_sec_hi) << 32) | tv_sec_lo;
  gint64 time_ns = seconds * kNanosecondsPerSecond + tv_nsec;
  g_signal_emit(self, fl_subsurface_signals[SIGNAL_PRESENTED], 0, time_ns,
                static_cast<gint64>(refresh));
}

static void feedback_discarded(void* data,
                               struct wp_presentation_feedback* feedback) {
  clear_feedback(FL_SUBSURFACE(data));
}

static const struct wp_presentation_feedback_listener kFeedbackListener = {
    .sync_output = feedback_sync_output,
    .presented = feedback_presented,
    .discarded = feedback_discarded,
};

static void fl_subsurface_dispose(GObject* object) {
  FlSubsurface* self = FL_SUBSURFACE(object);

  clear_feedback(self);
  g_clear_pointer(&self->subsurface, wl_subsurface_destroy);
  g_clear_pointer(&self->surface, wl_surface_destroy);

  G_OBJECT_CLASS(fl_subsurface_parent_class)->dispose(object);
}

static void fl_subsurface_finalize(GObject* object) {
  FlSubsurface* self = FL_SUBSURFACE(object);

  g_mutex_clear(&self->feedback_mutex);

  G_OBJECT_CLASS(fl_subsurface_parent_class)->finalize(object);
}

static void fl_subsurface_class_init(FlSubsurfaceClass* klass) {
  GObjectClass* object_class = G_OBJECT_CLASS(klass);
  object_class->dispose = fl_subsurface_dispose;
  object_class->finalize = fl_subsurface_finalize;

  fl_subsurface_signals[SIGNAL_PRESENTED] = g_signal_new(
      "presented", fl_subsurface_get_type(), G_SIGNAL_RUN_LAST, 0, NULL, NULL,
      NULL, G_TYPE_NONE, 2, G_TYPE_INT64, G_TYPE_INT64);
}

static void fl_subsurface_init(FlSubsurface* self) {
  g_mutex_init(&self->feedback_mutex);
}

FlSubsurface* fl_subsurface_new(struct wl_compositor* compositor,
                                struct wl_subcompositor* subcompositor,
                                struct wp_presentation* presentation,
                                struct wl_surface* parent_surface) {
  FlSubsurface* self =
      FL_SUBSURFACE(g_object_new(fl_subsurface_get_type(), nullptr));

  self->surface = wl_compositor_create_surface(compositor);
  self->subsurface = wl_subcompositor_get_subsurface(
      subcompositor, self->surface, parent_surface);
  self->presentation = presentation;

  // Give the subsurface an empty input region so pointer, touch and keyboard
  // events pass through to the parent (GTK) surface, which handles all input
  // for the view.
  struct wl_region* input_region = wl_compositor_create_region(compositor);
  wl_surface_set_input_region(self->surface, input_region);
  wl_region_destroy(input_region);

  return self;
}

struct wl_surface* fl_subsurface_get_surface(FlSubsurface* self) {
  g_return_val_if_fail(FL_IS_SUBSURFACE(self), nullptr);
  return self->surface;
}

void fl_subsurface_set_position(FlSubsurface* self, gint x, gint y) {
  g_return_if_fail(FL_IS_SUBSURFACE(self));
  wl_subsurface_set_position(self->subsurface, x, y);
}

void fl_subsurface_request_presentation_time(FlSubsurface* self) {
  g_return_if_fail(FL_IS_SUBSURFACE(self));

  if (self->presentation == nullptr) {
    return;
  }

  g_mutex_lock(&self->feedback_mutex);
  if (self->feedback == nullptr) {
    self->feedback =
        wp_presentation_feedback(self->presentation, self->surface);
    wp_presentation_feedback_add_listener(self->feedback, &kFeedbackListener,
                                          self);
  }
  g_mutex_unlock(&self->feedback_mutex);
}

void fl_subsurface_set_sync(FlSubsurface* self) {
  g_return_if_fail(FL_IS_SUBSURFACE(self));
  wl_subsurface_set_sync(self->subsurface);
}

void fl_subsurface_set_desync(FlSubsurface* self) {
  g_return_if_fail(FL_IS_SUBSURFACE(self));
  wl_subsurface_set_desync(self->subsurface);
}
