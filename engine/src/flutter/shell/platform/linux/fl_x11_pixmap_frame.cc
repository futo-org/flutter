// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_x11_pixmap_frame.h"

#include <X11/Xlib-xcb.h>
#include <cairo-xlib.h>
#include <epoxy/egl.h>
#include <gdk/gdkx.h>

#include <cstdlib>

#include "flutter/shell/platform/linux/fl_framebuffer.h"
#include "flutter/shell/platform/linux/fl_gl_fence.h"
#include "flutter/shell/platform/linux/fl_x11_pixmap.h"

static constexpr gint kNoFrame = -1;

// The X11 connection of the display, which both threads use.
typedef struct {
  // Used by the GTK thread to draw the pixmaps with cairo.
  Display* xdisplay;

  // Used by the raster thread to create pixmaps, as unlike Xlib it is thread
  // safe.
  xcb_connection_t* connection;

  // Root window of the screen the pixmaps are created for.
  xcb_window_t root;

  // Visual matching the depth of the pixmaps, used to draw them.
  Visual* visual;
} X11Connection;

struct _FlX11PixmapFrame {
  GObject parent_instance;

  FlOpenGLManager* opengl_manager;

  X11Connection x11;

  // Framebuffer the layers are composited into before the frame is drawn into a
  // pixmap. This matches the format the engine rendered with, which the pixmaps
  // may not, see fl_compositor_opengl_get_frame_format().
  FlFramebuffer* framebuffer;

  // Pixmaps frames are drawn into in turn.
  FlX11Pixmap* pixmaps[2];

  // Index in [pixmaps] of the current frame, or kNoFrame if there is none.
  gint current;

  // Reached once the current frame has finished rendering, or NULL if it has.
  FlGLFence* fence;
};

G_DEFINE_TYPE(FlX11PixmapFrame, fl_x11_pixmap_frame, G_TYPE_OBJECT)

static EGLDisplay get_egl_display(FlX11PixmapFrame* self) {
  return fl_opengl_manager_get_display(self->opengl_manager);
}

static FlX11Pixmap* create_pixmap(FlX11PixmapFrame* self,
                                  size_t width,
                                  size_t height) {
  return fl_x11_pixmap_new(self->x11.connection, self->x11.root,
                           get_egl_display(self), width, height);
}

// Checks the driver can render into pixmaps by making one.
static gboolean can_render_into_pixmaps(FlX11PixmapFrame* self) {
  if (!fl_opengl_manager_make_platform_current(self->opengl_manager)) {
    return FALSE;
  }

  // Released while the context it was made with is current.
  FlX11Pixmap* pixmap = create_pixmap(self, 1, 1);
  gboolean result = pixmap != nullptr;
  g_clear_object(&pixmap);

  fl_opengl_manager_clear_current(self->opengl_manager);

  return result;
}

// Blocks until the X server has processed all requests sent before now.
static void sync_x_server(FlX11PixmapFrame* self) {
  free(xcb_get_input_focus_reply(self->x11.connection,
                                 xcb_get_input_focus(self->x11.connection),
                                 nullptr));
}

// Gets the pixmap at @index ready for a frame of the given size to be drawn
// into it.
static gboolean prepare_pixmap(FlX11PixmapFrame* self,
                               gint index,
                               size_t width,
                               size_t height) {
  FlX11Pixmap* pixmap = self->pixmaps[index];
  if (pixmap != nullptr && fl_x11_pixmap_get_width(pixmap) == width &&
      fl_x11_pixmap_get_height(pixmap) == height) {
    // GTK may have drawn the previous frame in this pixmap; the X server has to
    // have processed that before the pixmap is overwritten.
    sync_x_server(self);
    return TRUE;
  }

  g_clear_object(&self->pixmaps[index]);
  self->pixmaps[index] = create_pixmap(self, width, height);
  return self->pixmaps[index] != nullptr;
}

// Drops the current frame and the resources it uses. Must be called with an
// OpenGL context current.
static void clear_frame(FlX11PixmapFrame* self) {
  g_clear_object(&self->fence);
  g_clear_object(&self->pixmaps[0]);
  g_clear_object(&self->pixmaps[1]);
  g_clear_object(&self->framebuffer);
  self->current = kNoFrame;
}

static void fl_x11_pixmap_frame_dispose(GObject* object) {
  FlX11PixmapFrame* self = FL_X11_PIXMAP_FRAME(object);

  // Releasing the frame needs a context that shares resources with the engine,
  // and libepoxy needs one to find the EGL functions. The raster thread can
  // release the renderer, in which case the engine context is already current.
  if (self->opengl_manager != nullptr) {
    gboolean needs_context = eglGetCurrentContext() == EGL_NO_CONTEXT;
    if (needs_context) {
      fl_opengl_manager_make_platform_current(self->opengl_manager);
    }
    clear_frame(self);
    if (needs_context) {
      fl_opengl_manager_clear_current(self->opengl_manager);
    }
  }
  g_clear_object(&self->opengl_manager);

  G_OBJECT_CLASS(fl_x11_pixmap_frame_parent_class)->dispose(object);
}

static void fl_x11_pixmap_frame_class_init(FlX11PixmapFrameClass* klass) {
  G_OBJECT_CLASS(klass)->dispose = fl_x11_pixmap_frame_dispose;
}

static void fl_x11_pixmap_frame_init(FlX11PixmapFrame* self) {
  self->current = kNoFrame;
}

FlX11PixmapFrame* fl_x11_pixmap_frame_new(FlOpenGLManager* opengl_manager,
                                          GdkDisplay* display) {
  g_return_val_if_fail(FL_IS_OPENGL_MANAGER(opengl_manager), nullptr);
  g_return_val_if_fail(GDK_IS_DISPLAY(display), nullptr);

  if (!GDK_IS_X11_DISPLAY(display)) {
    return nullptr;
  }

  EGLDisplay egl_display = fl_opengl_manager_get_display(opengl_manager);
  if (egl_display == EGL_NO_DISPLAY ||
      !epoxy_has_egl_extension(egl_display, "EGL_KHR_image_pixmap")) {
    return nullptr;
  }

  // The pixmaps keep the alpha channel of the frame, so they need a visual with
  // one to be drawn.
  GdkScreen* screen = gdk_display_get_default_screen(display);
  GdkVisual* visual = gdk_screen_get_rgba_visual(screen);
  if (visual == nullptr) {
    return nullptr;
  }

  g_autoptr(FlX11PixmapFrame) self = FL_X11_PIXMAP_FRAME(
      g_object_new(fl_x11_pixmap_frame_get_type(), nullptr));
  self->opengl_manager = FL_OPENGL_MANAGER(g_object_ref(opengl_manager));
  self->x11.xdisplay = gdk_x11_display_get_xdisplay(display);
  self->x11.connection = XGetXCBConnection(self->x11.xdisplay);
  self->x11.root = gdk_x11_window_get_xid(gdk_screen_get_root_window(screen));
  self->x11.visual = gdk_x11_visual_get_xvisual(visual);

  if (!can_render_into_pixmaps(self)) {
    return nullptr;
  }

  return FL_X11_PIXMAP_FRAME(g_steal_pointer(&self));
}

void fl_x11_pixmap_frame_composite(FlX11PixmapFrame* self,
                                   FlCompositorOpenGL* compositor,
                                   const FlutterLayer** layers,
                                   size_t layers_count) {
  g_return_if_fail(FL_IS_X11_PIXMAP_FRAME(self));

  size_t width, height;
  if (layers_count > 0) {
    width = layers[0]->size.width;
    height = layers[0]->size.height;
  } else if (self->framebuffer != nullptr) {
    // A frame with nothing to rasterize, e.g. everything painted was fully
    // transparent, has no layers and so no size. Keep the current size so the
    // frame is still drawn (showing the view background) rather than skipped -
    // the contents are cleared when the layers are composited below.
    width = fl_framebuffer_get_width(self->framebuffer);
    height = fl_framebuffer_get_height(self->framebuffer);
  } else {
    // Nothing has been rendered yet, so there is nothing to clear.
    return;
  }

  // A zero-sized layer has no content to show.
  if (width == 0 || height == 0) {
    clear_frame(self);
    return;
  }

  GLint saved_draw_framebuffer_binding;
  glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &saved_draw_framebuffer_binding);
  GLint saved_read_framebuffer_binding;
  glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &saved_read_framebuffer_binding);

  if (self->framebuffer == nullptr ||
      fl_framebuffer_get_width(self->framebuffer) != width ||
      fl_framebuffer_get_height(self->framebuffer) != height) {
    GLint general_format =
        fl_compositor_opengl_get_frame_format(layers, layers_count);
    g_clear_object(&self->framebuffer);
    self->framebuffer =
        fl_framebuffer_new(general_format, width, height, FALSE);
  }

  gint next = self->current == 0 ? 1 : 0;
  gboolean have_pixmap = prepare_pixmap(self, next, width, height);
  if (have_pixmap) {
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
                      fl_framebuffer_get_id(self->framebuffer));
    fl_compositor_opengl_composite_layers(compositor, layers, layers_count);

    // OpenGL stores the bottom row first and X11 the top row first.
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER,
                      fl_x11_pixmap_get_framebuffer_id(self->pixmaps[next]));
    fl_compositor_opengl_draw_flipped(compositor, self->framebuffer);
  }

  glBindFramebuffer(GL_DRAW_FRAMEBUFFER, saved_draw_framebuffer_binding);
  glBindFramebuffer(GL_READ_FRAMEBUFFER, saved_read_framebuffer_binding);

  if (!have_pixmap) {
    clear_frame(self);
    return;
  }

  // GTK has the X server draw the pixmap, and the X server doesn't know when
  // OpenGL has finished rendering into it.
  g_clear_object(&self->fence);
  if (fl_compositor_opengl_can_fence(compositor)) {
    self->fence = fl_gl_fence_new(self->opengl_manager);
  } else {
    glFinish();
  }

  self->current = next;
}

void fl_x11_pixmap_frame_get_size(FlX11PixmapFrame* self,
                                  size_t* width,
                                  size_t* height) {
  g_return_if_fail(FL_IS_X11_PIXMAP_FRAME(self));

  if (self->current != kNoFrame) {
    *width = fl_x11_pixmap_get_width(self->pixmaps[self->current]);
    *height = fl_x11_pixmap_get_height(self->pixmaps[self->current]);
  } else {
    *width = 0;
    *height = 0;
  }
}

gboolean fl_x11_pixmap_frame_draw(FlX11PixmapFrame* self,
                                  cairo_t* cr,
                                  gint scale_factor) {
  g_return_val_if_fail(FL_IS_X11_PIXMAP_FRAME(self), FALSE);

  if (self->current == kNoFrame) {
    return FALSE;
  }

  // libepoxy finds the EGL fence functions through the current context, so one
  // has to be current even though the waiting is done by this thread.
  if (self->fence != nullptr) {
    fl_opengl_manager_make_platform_current(self->opengl_manager);
    fl_gl_fence_wait_for_completion(self->fence);
    g_clear_object(&self->fence);
    fl_opengl_manager_clear_current(self->opengl_manager);
  }

  // GTK draws windows with Xlib surfaces, so this is done by the X server.
  FlX11Pixmap* pixmap = self->pixmaps[self->current];
  cairo_surface_t* surface = cairo_xlib_surface_create(
      self->x11.xdisplay, fl_x11_pixmap_get_xid(pixmap), self->x11.visual,
      fl_x11_pixmap_get_width(pixmap), fl_x11_pixmap_get_height(pixmap));

  cairo_save(cr);
  cairo_scale(cr, 1.0 / scale_factor, 1.0 / scale_factor);
  cairo_set_source_surface(cr, surface, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);

  cairo_surface_destroy(surface);

  return TRUE;
}
