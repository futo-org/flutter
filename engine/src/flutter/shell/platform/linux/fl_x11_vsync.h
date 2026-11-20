// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_VSYNC_H_
#define FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_VSYNC_H_

#include <gtk/gtk.h>

G_BEGIN_DECLS

G_DECLARE_FINAL_TYPE(FlX11Vsync, fl_x11_vsync, FL, X11_VSYNC, GObject)

/**
 * FlX11VsyncCallback:
 * @baton: the baton passed to fl_x11_vsync_wait().
 * @frame_start_time_nanos: when the frame starts, on the monotonic clock.
 * @frame_target_time_nanos: when the next frame is expected to start.
 * @user_data: user data passed to fl_x11_vsync_new().
 *
 * Called when a frame can start. May be called from any thread.
 */
typedef void (*FlX11VsyncCallback)(intptr_t baton,
                                   uint64_t frame_start_time_nanos,
                                   uint64_t frame_target_time_nanos,
                                   gpointer user_data);

/**
 * FlX11Vsync:
 *
 * #FlX11Vsync times frames to the refresh of the monitor a window is on.
 *
 * Frames are started on the vblanks reported by the X11 Present extension. The
 * NVIDIA proprietary driver doesn't report them reliably, so there frames are
 * instead started at the refresh rate of the monitor. Frames also fall back to
 * this when vblanks are not reported, e.g. while the window is not mapped.
 */

/**
 * fl_x11_vsync_new:
 * @display: (allow-none): the #GdkDisplay the frames are shown on.
 * @callback: function to call when a frame can start.
 * @user_data: user data to pass to @callback.
 *
 * Creates an object to time frames on an X11 display. Must be called on the
 * GTK thread.
 *
 * Returns: (transfer full) (allow-none): a new #FlX11Vsync, or %NULL if
 * @display is not an X11 display.
 */
FlX11Vsync* fl_x11_vsync_new(GdkDisplay* display,
                             FlX11VsyncCallback callback,
                             gpointer user_data);

/**
 * fl_x11_vsync_set_window:
 * @vsync: an #FlX11Vsync.
 * @window: the toplevel window the frames are shown in.
 *
 * Sets the window to time frames to. Call again when the window moves, so the
 * refresh rate of the monitor it is on is used. Must be called on the GTK
 * thread. Frames are timed to the screen until this is called.
 */
void fl_x11_vsync_set_window(FlX11Vsync* vsync, GdkWindow* window);

/**
 * fl_x11_vsync_wait:
 * @vsync: an #FlX11Vsync.
 * @baton: a value to pass to the callback, which must not be zero.
 *
 * Requests the callback to be called when the next frame can start. Only one
 * request may be pending at a time. May be called from any thread.
 */
void fl_x11_vsync_wait(FlX11Vsync* vsync, intptr_t baton);

/**
 * fl_x11_vsync_stop:
 * @vsync: an #FlX11Vsync.
 *
 * Stops waiting for vblanks and completes the pending request. Requests made
 * after this are completed straight away. Must be called on the GTK thread.
 */
void fl_x11_vsync_stop(FlX11Vsync* vsync);

G_END_DECLS

#endif  // FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_VSYNC_H_
