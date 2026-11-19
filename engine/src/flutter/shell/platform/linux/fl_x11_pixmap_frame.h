// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#ifndef FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_PIXMAP_FRAME_H_
#define FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_PIXMAP_FRAME_H_

#include <gtk/gtk.h>

#include "flutter/shell/platform/embedder/embedder.h"
#include "flutter/shell/platform/linux/fl_compositor_opengl.h"
#include "flutter/shell/platform/linux/fl_opengl_manager.h"

G_BEGIN_DECLS

G_DECLARE_FINAL_TYPE(FlX11PixmapFrame,
                     fl_x11_pixmap_frame,
                     FL,
                     X11_PIXMAP_FRAME,
                     GObject)

/**
 * FlX11PixmapFrame:
 *
 * #FlX11PixmapFrame holds the rendered frame of a view in X11 pixmaps, which
 * GTK draws with the X server. The frame stays on the GPU the whole way, so
 * unlike #FlOpenGLFrame it isn't copied through CPU memory, and GTK doesn't
 * need an OpenGL context (GLX) to draw it.
 *
 * Frames are drawn into two pixmaps in turn, so a frame can be rendered while
 * GTK draws the previous one. This object is not thread safe, the caller is
 * responsible for synchronizing access to it.
 */

/**
 * fl_x11_pixmap_frame_new:
 * @opengl_manager: the #FlOpenGLManager the engine renders with.
 * @display: the #GdkDisplay the frame is drawn on.
 *
 * Creates an object to hold frames in X11 pixmaps. Must be called on the GTK
 * thread.
 *
 * Returns: (transfer full) (allow-none): a new #FlX11PixmapFrame, or %NULL if
 * @display is not an X11 display or the driver can't render into pixmaps.
 */
FlX11PixmapFrame* fl_x11_pixmap_frame_new(FlOpenGLManager* opengl_manager,
                                          GdkDisplay* display);

/**
 * fl_x11_pixmap_frame_composite:
 * @frame: an #FlX11PixmapFrame.
 * @compositor: the #FlCompositorOpenGL to composite with.
 * @layers: layers to composite.
 * @layers_count: number of layers.
 *
 * Composites @layers into the next pixmap and makes it the current frame. Must
 * be called with the engine's rendering context current.
 */
void fl_x11_pixmap_frame_composite(FlX11PixmapFrame* frame,
                                   FlCompositorOpenGL* compositor,
                                   const FlutterLayer** layers,
                                   size_t layers_count);

/**
 * fl_x11_pixmap_frame_get_size:
 * @frame: an #FlX11PixmapFrame.
 * @width: (out): location for the width in pixels.
 * @height: (out): location for the height in pixels.
 *
 * Gets the size of the current frame in pixels. The size is zero if no frame
 * has been composited yet.
 */
void fl_x11_pixmap_frame_get_size(FlX11PixmapFrame* frame,
                                  size_t* width,
                                  size_t* height);

/**
 * fl_x11_pixmap_frame_draw:
 * @frame: an #FlX11PixmapFrame.
 * @cr: the Cairo context to draw into.
 * @scale_factor: the window scale factor.
 *
 * Draws the current frame into @cr, blending it over what is already there.
 * Must be called on the GTK thread.
 *
 * Returns: %TRUE if a frame was drawn.
 */
gboolean fl_x11_pixmap_frame_draw(FlX11PixmapFrame* frame,
                                  cairo_t* cr,
                                  gint scale_factor);

G_END_DECLS

#endif  // FLUTTER_SHELL_PLATFORM_LINUX_FL_X11_PIXMAP_FRAME_H_
