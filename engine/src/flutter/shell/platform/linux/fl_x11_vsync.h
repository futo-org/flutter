// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_VSYNC_H_
#define FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_VSYNC_H_

#include "flutter/shell/platform/linux/fl_vsync.h"

G_BEGIN_DECLS

G_DECLARE_FINAL_TYPE(FlX11Vsync, fl_x11_vsync, FL, X11_VSYNC, FlVsync)

/**
 * FlX11Vsync:
 *
 * #FlX11Vsync is an #FlVsync that starts frames on the vblanks reported by the
 * X11 Present extension. The NVIDIA proprietary driver doesn't report them
 * reliably, so there frames are started on the timer instead. Frames also fall
 * back to the timer when vblanks are not reported, e.g. while the window is not
 * mapped.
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
                             FlVsyncCallback callback,
                             gpointer user_data);

G_END_DECLS

#endif  // FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_VSYNC_H_
