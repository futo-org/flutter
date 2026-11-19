// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_x11_pixmap.h"

#include <epoxy/egl.h>

static constexpr uint8_t kDepth = 32;

struct _FlX11Pixmap {
  GObject parent_instance;

  xcb_connection_t* connection;
  EGLDisplay egl_display;

  size_t width;
  size_t height;

  // X11 pixmap and the EGLImage that shares its memory with OpenGL.
  xcb_pixmap_t xid;
  EGLImageKHR image;

  // OpenGL texture using the image, and the framebuffer that renders into it.
  GLuint texture_id;
  GLuint framebuffer_id;

  // Context the framebuffer was made in. Unlike textures, framebuffers are not
  // shared between contexts.
  EGLContext context;
};

G_DEFINE_TYPE(FlX11Pixmap, fl_x11_pixmap, G_TYPE_OBJECT)

static void fl_x11_pixmap_dispose(GObject* object) {
  FlX11Pixmap* self = FL_X11_PIXMAP(object);

  // In any other context the name may belong to another framebuffer. The
  // framebuffer is released with its context in that case.
  if (self->framebuffer_id != 0 && eglGetCurrentContext() == self->context) {
    glDeleteFramebuffers(1, &self->framebuffer_id);
  }
  self->framebuffer_id = 0;
  if (self->texture_id != 0) {
    glDeleteTextures(1, &self->texture_id);
    self->texture_id = 0;
  }
  if (self->image != EGL_NO_IMAGE_KHR) {
    eglDestroyImageKHR(self->egl_display, self->image);
    self->image = EGL_NO_IMAGE_KHR;
  }
  if (self->xid != XCB_NONE) {
    xcb_free_pixmap(self->connection, self->xid);
    xcb_flush(self->connection);
    self->xid = XCB_NONE;
  }

  G_OBJECT_CLASS(fl_x11_pixmap_parent_class)->dispose(object);
}

static void fl_x11_pixmap_class_init(FlX11PixmapClass* klass) {
  G_OBJECT_CLASS(klass)->dispose = fl_x11_pixmap_dispose;
}

static void fl_x11_pixmap_init(FlX11Pixmap* self) {
  self->xid = XCB_NONE;
  self->image = EGL_NO_IMAGE_KHR;
  self->context = EGL_NO_CONTEXT;
}

static GLuint create_texture(EGLImageKHR image) {
  GLint saved_texture_binding;
  glGetIntegerv(GL_TEXTURE_BINDING_2D, &saved_texture_binding);

  GLuint texture_id;
  glGenTextures(1, &texture_id);
  glBindTexture(GL_TEXTURE_2D, texture_id);
  glEGLImageTargetTexture2DOES(GL_TEXTURE_2D, image);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
  glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);

  glBindTexture(GL_TEXTURE_2D, saved_texture_binding);

  return texture_id;
}

// Creates a framebuffer rendering into @texture_id, or returns 0 if the driver
// can't render into it.
static GLuint create_framebuffer(GLuint texture_id) {
  GLint saved_framebuffer_binding;
  glGetIntegerv(GL_FRAMEBUFFER_BINDING, &saved_framebuffer_binding);

  GLuint framebuffer_id;
  glGenFramebuffers(1, &framebuffer_id);
  glBindFramebuffer(GL_FRAMEBUFFER, framebuffer_id);
  glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D,
                         texture_id, 0);
  GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);

  glBindFramebuffer(GL_FRAMEBUFFER, saved_framebuffer_binding);

  if (status != GL_FRAMEBUFFER_COMPLETE) {
    glDeleteFramebuffers(1, &framebuffer_id);
    return 0;
  }

  return framebuffer_id;
}

FlX11Pixmap* fl_x11_pixmap_new(xcb_connection_t* connection,
                               xcb_drawable_t drawable,
                               EGLDisplay egl_display,
                               size_t width,
                               size_t height) {
  g_return_val_if_fail(connection != nullptr, nullptr);

  if (!epoxy_has_gl_extension("GL_OES_EGL_image")) {
    g_warning("Unable to share X11 pixmaps with OpenGL, no GL_OES_EGL_image");
    return nullptr;
  }

  g_autoptr(FlX11Pixmap) self =
      FL_X11_PIXMAP(g_object_new(fl_x11_pixmap_get_type(), nullptr));
  self->connection = connection;
  self->egl_display = egl_display;
  self->width = width;
  self->height = height;

  self->xid = xcb_generate_id(connection);
  xcb_create_pixmap(connection, kDepth, self->xid, drawable, width, height);

  const EGLint image_attributes[] = {EGL_IMAGE_PRESERVED_KHR, EGL_TRUE,
                                     EGL_NONE};
  self->image = eglCreateImageKHR(
      egl_display, EGL_NO_CONTEXT, EGL_NATIVE_PIXMAP_KHR,
      reinterpret_cast<EGLClientBuffer>(static_cast<uintptr_t>(self->xid)),
      image_attributes);
  if (self->image == EGL_NO_IMAGE_KHR) {
    g_warning("Failed to create EGLImage for X11 pixmap");
    return nullptr;
  }

  self->texture_id = create_texture(self->image);
  self->framebuffer_id = create_framebuffer(self->texture_id);
  self->context = eglGetCurrentContext();
  if (self->framebuffer_id == 0) {
    g_warning("Unable to render into X11 pixmap with OpenGL");
    return nullptr;
  }

  return FL_X11_PIXMAP(g_steal_pointer(&self));
}

xcb_pixmap_t fl_x11_pixmap_get_xid(FlX11Pixmap* self) {
  g_return_val_if_fail(FL_IS_X11_PIXMAP(self), XCB_NONE);
  return self->xid;
}

GLuint fl_x11_pixmap_get_framebuffer_id(FlX11Pixmap* self) {
  g_return_val_if_fail(FL_IS_X11_PIXMAP(self), 0);
  return self->framebuffer_id;
}

size_t fl_x11_pixmap_get_width(FlX11Pixmap* self) {
  g_return_val_if_fail(FL_IS_X11_PIXMAP(self), 0);
  return self->width;
}

size_t fl_x11_pixmap_get_height(FlX11Pixmap* self) {
  g_return_val_if_fail(FL_IS_X11_PIXMAP(self), 0);
  return self->height;
}
