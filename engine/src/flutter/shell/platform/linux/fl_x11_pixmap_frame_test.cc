// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_x11_pixmap_frame.h"

#include "gtest/gtest.h"

#include "flutter/shell/platform/linux/fl_framebuffer.h"
#include "flutter/shell/platform/linux/testing/linux_test.h"
#include "flutter/shell/platform/linux/testing/mock_epoxy.h"

constexpr size_t kWidth = 100;
constexpr size_t kHeight = 200;

// gdk_display_get_default() is mocked to return a Wayland display, so the
// display manager is used to get the X11 display the tests run on.
static GdkDisplay* get_display() {
  return gdk_display_manager_get_default_display(gdk_display_manager_get());
}

class FlX11PixmapFrameTest : public flutter::testing::LinuxTest {
 protected:
  void SetUp() override {
    // The pixmaps are created on the X server the tests run on, which needs a
    // visual with an alpha channel to draw them.
    if (gdk_screen_get_rgba_visual(
            gdk_display_get_default_screen(get_display())) == nullptr) {
      GTEST_SKIP() << "X server has no RGBA visual";
    }

    ON_CALL(epoxy, epoxy_has_gl_extension(::testing::StrEq("GL_OES_EGL_image")))
        .WillByDefault(::testing::Return(true));

    opengl_manager = fl_opengl_manager_new();
    compositor = fl_compositor_opengl_new(opengl_manager);
  }

  void TearDown() override {
    g_clear_object(&compositor);
    g_clear_object(&opengl_manager);
    LinuxTest::TearDown();
  }

  FlX11PixmapFrame* CreateFrame() {
    return fl_x11_pixmap_frame_new(opengl_manager, get_display());
  }

  void Composite(FlX11PixmapFrame* frame, size_t width, size_t height) {
    g_autoptr(FlFramebuffer) framebuffer =
        fl_framebuffer_new(GL_RGBA, width, height, FALSE);
    FlutterBackingStore backing_store = {
        .type = kFlutterBackingStoreTypeOpenGL,
        .open_gl = {
            .type = kFlutterOpenGLTargetTypeFramebuffer,
            .framebuffer = {.target = GL_RGBA8, .user_data = framebuffer}}};
    FlutterLayer layer = {
        .type = kFlutterLayerContentTypeBackingStore,
        .backing_store = &backing_store,
        .offset = {0, 0},
        .size = {static_cast<double>(width), static_cast<double>(height)}};
    const FlutterLayer* layers[1] = {&layer};
    fl_x11_pixmap_frame_composite(frame, compositor, layers, 1);
  }

  ::testing::NiceMock<flutter::testing::MockEpoxy> epoxy;
  FlOpenGLManager* opengl_manager = nullptr;
  FlCompositorOpenGL* compositor = nullptr;
};

TEST_F(FlX11PixmapFrameTest, New) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  EXPECT_NE(frame, nullptr);
}

TEST_F(FlX11PixmapFrameTest, UnsupportedWithoutImagePixmap) {
  EXPECT_CALL(epoxy,
              epoxy_has_egl_extension(::testing::_,
                                      ::testing::StrEq("EGL_KHR_image_pixmap")))
      .WillRepeatedly(::testing::Return(false));

  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  EXPECT_EQ(frame, nullptr);
}

// Some drivers can share pixmaps with OpenGL but not render into them.
TEST_F(FlX11PixmapFrameTest, UnsupportedIfPixmapNotRenderable) {
  EXPECT_CALL(epoxy, glCheckFramebufferStatus)
      .WillRepeatedly(::testing::Return(GL_FRAMEBUFFER_UNSUPPORTED));

  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  EXPECT_EQ(frame, nullptr);
}

TEST_F(FlX11PixmapFrameTest, GetSizeInitiallyZero) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  size_t width = 123;
  size_t height = 456;
  fl_x11_pixmap_frame_get_size(frame, &width, &height);
  EXPECT_EQ(width, 0u);
  EXPECT_EQ(height, 0u);
}

// The frame is drawn into the pixmap upside down, as X11 stores the top row
// first and OpenGL the bottom row.
TEST_F(FlX11PixmapFrameTest, Composite) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  EXPECT_CALL(epoxy, glViewport).Times(::testing::AnyNumber());
  EXPECT_CALL(epoxy, glViewport(0, 0, kWidth, kHeight));

  Composite(frame, kWidth, kHeight);

  size_t width = 0;
  size_t height = 0;
  fl_x11_pixmap_frame_get_size(frame, &width, &height);
  EXPECT_EQ(width, kWidth);
  EXPECT_EQ(height, kHeight);
}

// Frames are drawn into two pixmaps in turn, which are reused while the frame
// size doesn't change.
TEST_F(FlX11PixmapFrameTest, ReusesPixmaps) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  EXPECT_CALL(epoxy, eglCreateImageKHR).Times(2);

  Composite(frame, kWidth, kHeight);
  Composite(frame, kWidth, kHeight);
  Composite(frame, kWidth, kHeight);
}

TEST_F(FlX11PixmapFrameTest, ResizeReplacesPixmap) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  Composite(frame, kWidth, kHeight);
  Composite(frame, kWidth, kHeight);

  EXPECT_CALL(epoxy, eglCreateImageKHR).Times(1);
  Composite(frame, kWidth + 10, kHeight + 10);

  size_t width = 0;
  size_t height = 0;
  fl_x11_pixmap_frame_get_size(frame, &width, &height);
  EXPECT_EQ(width, kWidth + 10);
  EXPECT_EQ(height, kHeight + 10);
}

TEST_F(FlX11PixmapFrameTest, ZeroSizeClearsFrame) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  Composite(frame, kWidth, kHeight);
  Composite(frame, 0, 0);

  size_t width = 123;
  size_t height = 456;
  fl_x11_pixmap_frame_get_size(frame, &width, &height);
  EXPECT_EQ(width, 0u);
  EXPECT_EQ(height, 0u);
}

TEST_F(FlX11PixmapFrameTest, DrawWithoutFrame) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  cairo_surface_t* surface =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kWidth, kHeight);
  cairo_t* cr = cairo_create(surface);
  EXPECT_FALSE(fl_x11_pixmap_frame_draw(frame, cr, 1));
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
}

// The X server draws the pixmap, so the rendering has to have completed first.
TEST_F(FlX11PixmapFrameTest, DrawWaitsForRendering) {
  g_autoptr(FlX11PixmapFrame) frame = CreateFrame();
  ASSERT_NE(frame, nullptr);

  Composite(frame, kWidth, kHeight);

  EXPECT_CALL(epoxy, eglClientWaitSyncKHR).Times(1);

  cairo_surface_t* surface =
      cairo_image_surface_create(CAIRO_FORMAT_ARGB32, kWidth, kHeight);
  cairo_t* cr = cairo_create(surface);
  EXPECT_TRUE(fl_x11_pixmap_frame_draw(frame, cr, 1));
  EXPECT_TRUE(fl_x11_pixmap_frame_draw(frame, cr, 1));
  cairo_destroy(cr);
  cairo_surface_destroy(surface);
}
