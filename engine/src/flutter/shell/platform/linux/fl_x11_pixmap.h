// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_PIXMAP_H_
#define FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_PIXMAP_H_

#include <epoxy/gl.h>
#include <glib-object.h>
#include <xcb/xcb.h>

#include "flutter/shell/platform/linux/fl_opengl_manager.h"

G_BEGIN_DECLS

G_DECLARE_FINAL_TYPE(FlX11Pixmap, fl_x11_pixmap, FL, X11_PIXMAP, GObject)

/**
 * FlX11Pixmap:
 *
 * #FlX11Pixmap is an X11 pixmap that can be rendered into with OpenGL. The
 * pixmap memory is shared with OpenGL through an EGLImage, so frames rendered
 * into it can be drawn by the X server without being copied through CPU
 * memory.
 *
 * The pixmap has a depth of 32 bits, so it keeps the alpha channel of the
 * frame. Its rows are stored top first, as X11 does, which is upside down
 * compared to OpenGL.
 */

/**
 * fl_x11_pixmap_new:
 * @connection: the XCB connection to create the pixmap on.
 * @drawable: a drawable on the screen to create the pixmap for.
 * @egl_display: the EGL display for @connection.
 * @width: width in pixels.
 * @height: height in pixels.
 *
 * Creates a new pixmap and an OpenGL framebuffer that renders into it. Requires
 * an OpenGL context on @egl_display to be current, and has to be released with
 * a context sharing resources with it current. OpenGL doesn't share
 * framebuffers between contexts, so if that isn't the context it was created in
 * the framebuffer is only released with that context.
 *
 * Returns: (transfer full) (allow-none): a new #FlX11Pixmap, or %NULL if the
 * pixmap can't be shared with OpenGL.
 */
FlX11Pixmap* fl_x11_pixmap_new(xcb_connection_t* connection,
                               xcb_drawable_t drawable,
                               EGLDisplay egl_display,
                               size_t width,
                               size_t height);

/**
 * fl_x11_pixmap_get_xid:
 * @pixmap: an #FlX11Pixmap.
 *
 * Gets the X11 ID of the pixmap.
 *
 * Returns: an X11 pixmap ID.
 */
xcb_pixmap_t fl_x11_pixmap_get_xid(FlX11Pixmap* pixmap);

/**
 * fl_x11_pixmap_get_framebuffer_id:
 * @pixmap: an #FlX11Pixmap.
 *
 * Gets the OpenGL framebuffer that renders into the pixmap.
 *
 * Returns: an OpenGL framebuffer ID.
 */
GLuint fl_x11_pixmap_get_framebuffer_id(FlX11Pixmap* pixmap);

/**
 * fl_x11_pixmap_get_width:
 * @pixmap: an #FlX11Pixmap.
 *
 * Gets the width of the pixmap.
 *
 * Returns: width in pixels.
 */
size_t fl_x11_pixmap_get_width(FlX11Pixmap* pixmap);

/**
 * fl_x11_pixmap_get_height:
 * @pixmap: an #FlX11Pixmap.
 *
 * Gets the height of the pixmap.
 *
 * Returns: height in pixels.
 */
size_t fl_x11_pixmap_get_height(FlX11Pixmap* pixmap);

G_END_DECLS

#endif  // FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_PIXMAP_H_
