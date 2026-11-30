// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_LINUX_FL_VSYNC_H_
#define FLUTTER_SHELL_PLATFORM_LINUX_FL_VSYNC_H_

#include <gtk/gtk.h>

G_BEGIN_DECLS

G_DECLARE_DERIVABLE_TYPE(FlVsync, fl_vsync, FL, VSYNC, GObject)

/**
 * FlVsyncCallback:
 * @baton: the baton passed to fl_vsync_wait().
 * @frame_start_time_nanos: when the frame starts, on the monotonic clock.
 * @frame_target_time_nanos: when the next frame is expected to start.
 * @user_data: user data passed with the callback.
 *
 * Called when a frame can start. May be called from any thread.
 */
typedef void (*FlVsyncCallback)(intptr_t baton,
                                uint64_t frame_start_time_nanos,
                                uint64_t frame_target_time_nanos,
                                gpointer user_data);

/**
 * FlVsync:
 *
 * #FlVsync times frames to the refresh of the monitor a window is on.
 *
 * Frames are started on a timer at the refresh rate of the monitor, in phase
 * with the vblanks reported with fl_vsync_notify_vblank(). Subclasses can
 * start frames on vblanks reported by the display server instead.
 */

struct _FlVsyncClass {
  GObjectClass parent_class;

  /**
   * Virtual method called by fl_vsync_set_window(). Subclasses must chain up.
   */
  void (*set_window)(FlVsync* vsync, GdkWindow* window);

  /**
   * Virtual method called by fl_vsync_wait(). The default implementation
   * completes the request with fl_vsync_complete_on_timer().
   */
  void (*wait)(FlVsync* vsync, intptr_t baton);

  /**
   * Virtual method called by fl_vsync_stop(). Subclasses must complete any
   * pending request.
   */
  void (*stop)(FlVsync* vsync);
};

/**
 * fl_vsync_new:
 * @callback: function to call when a frame can start.
 * @user_data: user data to pass to @callback.
 *
 * Creates an object to time frames on a timer.
 *
 * Returns: a new #FlVsync.
 */
FlVsync* fl_vsync_new(FlVsyncCallback callback, gpointer user_data);

/**
 * fl_vsync_set_callback:
 * @vsync: an #FlVsync.
 * @callback: function to call when a frame can start.
 * @user_data: user data to pass to @callback.
 *
 * Sets the function to call when a frame can start. Called by subclass
 * constructors, before any requests are made.
 */
void fl_vsync_set_callback(FlVsync* vsync,
                           FlVsyncCallback callback,
                           gpointer user_data);

/**
 * fl_vsync_set_window:
 * @vsync: an #FlVsync.
 * @window: the toplevel window the frames are shown in.
 *
 * Sets the window to time frames to. Call again when the window moves, so the
 * refresh rate of the monitor it is on is used. Must be called on the GTK
 * thread.
 */
void fl_vsync_set_window(FlVsync* vsync, GdkWindow* window);

/**
 * fl_vsync_wait:
 * @vsync: an #FlVsync.
 * @baton: a value to pass to the callback, which must not be zero.
 *
 * Requests the callback to be called when the next frame can start. Only one
 * request may be pending at a time. May be called from any thread.
 */
void fl_vsync_wait(FlVsync* vsync, intptr_t baton);

/**
 * fl_vsync_stop:
 * @vsync: an #FlVsync.
 *
 * Completes the pending request. Requests made after this are completed
 * straight away. Must be called on the GTK thread.
 */
void fl_vsync_stop(FlVsync* vsync);

/**
 * fl_vsync_notify_vblank:
 * @vsync: an #FlVsync.
 * @time_ns: when a vblank occurred, on the monotonic clock.
 * @frame_interval_ns: the time between vblanks, or zero if not known.
 *
 * Aligns the timer to a vblank of the monitor the frames are shown on. May be
 * called from any thread.
 */
void fl_vsync_notify_vblank(FlVsync* vsync,
                            gint64 time_ns,
                            gint64 frame_interval_ns);

/**
 * fl_vsync_get_frame_interval:
 * @vsync: an #FlVsync.
 *
 * Gets the time between frames. May be called from any thread.
 *
 * Returns: the time between frames in nanoseconds.
 */
gint64 fl_vsync_get_frame_interval(FlVsync* vsync);

/**
 * fl_vsync_complete:
 * @vsync: an #FlVsync.
 * @baton: the baton of the request.
 * @frame_start_time_ns: when the frame starts, on the monotonic clock.
 *
 * Completes a request. Called by subclasses. May be called from any thread.
 */
void fl_vsync_complete(FlVsync* vsync,
                       intptr_t baton,
                       gint64 frame_start_time_ns);

/**
 * fl_vsync_complete_on_timer:
 * @vsync: an #FlVsync.
 * @baton: the baton of the request.
 *
 * Completes a request with the frame starting on the first vblank of the timer
 * after now. Called by subclasses. May be called from any thread.
 */
void fl_vsync_complete_on_timer(FlVsync* vsync, intptr_t baton);

G_END_DECLS

#endif  // FLUTTER_SHELL_PLATFORM_LINUX_FL_VSYNC_H_
