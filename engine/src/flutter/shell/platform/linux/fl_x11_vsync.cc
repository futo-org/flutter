// Copyright 2013 The Flutter Authors. All rights reserved.
// Use of this source code is governed by a BSD-style license that can be
// found in the LICENSE file.

#include "flutter/shell/platform/linux/fl_x11_vsync.h"

#include <gdk/gdkx.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>
#include <xcb/present.h>

#include <cstdlib>
#include <cstring>

static constexpr gint64 kNanosecondsPerSecond = 1000000000;
static constexpr gint64 kDefaultFrameIntervalNanoseconds =
    kNanosecondsPerSecond / 60;

// How long to wait for a vblank, in frame intervals, before starting a frame
// anyway.
static constexpr gint64 kVblankTimeoutFrames = 2;

typedef struct {
  xcb_connection_t* connection;
  uint8_t opcode;
  xcb_window_t root;

  xcb_window_t window;
  uint32_t eid;
  unsigned int select_sequence;

  uint32_t serial;
  unsigned int request_sequence;
  uint32_t last_serial;

  uint64_t last_ust;
  uint64_t last_msc;
  gint64 frame_interval_ns;
} PresentConnection;

typedef struct {
  GMutex mutex;

  intptr_t baton;
  gint64 baton_time_ns;

  xcb_window_t window;
  gint64 frame_interval_ns;
  gboolean use_present;
} SharedState;

struct _FlX11Vsync {
  GObject parent_instance;

  GdkDisplay* display;

  FlX11VsyncCallback callback;
  gpointer callback_data;

  gint64 phase_ns;

  SharedState shared;

  PresentConnection present;
  GThread* thread;
  int wake_fd;
};

G_DEFINE_TYPE(FlX11Vsync, fl_x11_vsync, G_TYPE_OBJECT)

static gint64 get_time_ns() {
  return g_get_monotonic_time() * 1000;
}

static intptr_t take_baton(SharedState* shared) {
  intptr_t baton = shared->baton;
  shared->baton = 0;
  return baton;
}

static void complete_on_timer(FlX11Vsync* self,
                              intptr_t baton,
                              gint64 frame_interval_ns) {
  gint64 elapsed = get_time_ns() - self->phase_ns;
  gint64 frames = (elapsed + frame_interval_ns - 1) / frame_interval_ns;
  gint64 start = self->phase_ns + frames * frame_interval_ns;
  self->callback(baton, start, start + frame_interval_ns, self->callback_data);
}

static void fall_back_to_timer(FlX11Vsync* self) {
  g_mutex_lock(&self->shared.mutex);
  self->shared.use_present = FALSE;
  intptr_t baton = take_baton(&self->shared);
  gint64 frame_interval_ns = self->shared.frame_interval_ns;
  g_mutex_unlock(&self->shared.mutex);

  if (baton != 0) {
    complete_on_timer(self, baton, frame_interval_ns);
  }
}

static void wake(FlX11Vsync* self) {
  if (self->wake_fd >= 0) {
    eventfd_write(self->wake_fd, 1);
  }
}

static void select_window(PresentConnection* present, xcb_window_t window) {
  // Removes the event context. This fails harmlessly if the window has been
  // destroyed.
  if (present->window != XCB_NONE) {
    xcb_present_select_input(present->connection, present->eid, present->window,
                             0);
  }

  present->eid = xcb_generate_id(present->connection);
  present->select_sequence =
      xcb_present_select_input(present->connection, present->eid, window,
                               XCB_PRESENT_EVENT_MASK_COMPLETE_NOTIFY)
          .sequence;
  present->window = window;
  present->serial = 0;
  present->last_msc = 0;
  present->frame_interval_ns = 0;
}

// Requests an event on the next vblank of the monitor the window is on.
static void request_vblank(PresentConnection* present) {
  present->last_serial++;
  if (present->last_serial == 0) {
    present->last_serial++;
  }
  present->serial = present->last_serial;
  present->request_sequence =
      xcb_present_notify_msc(present->connection, present->window,
                             present->serial, 0, 1, 0)
          .sequence;
}

static void handle_complete_notify(FlX11Vsync* self,
                                   xcb_present_complete_notify_event_t* event) {
  PresentConnection* present = &self->present;

  // Events for requests that timed out or were made on a previous window are
  // stale.
  if (event->kind != XCB_PRESENT_COMPLETE_KIND_NOTIFY_MSC ||
      event->event != present->eid || event->serial != present->serial) {
    return;
  }
  present->serial = 0;

  // Drivers that don't report vblank times, e.g. NVIDIA, give no time.
  if (event->ust == 0) {
    fall_back_to_timer(self);
    return;
  }

  if (present->last_msc != 0 && event->msc > present->last_msc) {
    present->frame_interval_ns = (event->ust - present->last_ust) * 1000 /
                                 (event->msc - present->last_msc);
  }
  present->last_ust = event->ust;
  present->last_msc = event->msc;

  g_mutex_lock(&self->shared.mutex);
  intptr_t baton = take_baton(&self->shared);
  gint64 frame_interval_ns = present->frame_interval_ns != 0
                                 ? present->frame_interval_ns
                                 : self->shared.frame_interval_ns;
  g_mutex_unlock(&self->shared.mutex);

  if (baton != 0) {
    gint64 start = event->ust * 1000;
    self->callback(baton, start, start + frame_interval_ns,
                   self->callback_data);
  }
}

static void handle_error(FlX11Vsync* self, xcb_generic_error_t* error) {
  PresentConnection* present = &self->present;

  // Only errors for the current window matter, e.g. removing the event context
  // of a destroyed window is expected to fail.
  if (error->full_sequence != present->select_sequence &&
      error->full_sequence != present->request_sequence) {
    return;
  }

  // The window has been destroyed. Use the screen until another window is set.
  g_mutex_lock(&self->shared.mutex);
  if (self->shared.window == present->window) {
    self->shared.window = XCB_NONE;
  }
  g_mutex_unlock(&self->shared.mutex);
  present->window = XCB_NONE;
  present->serial = 0;
}

static void process_events(FlX11Vsync* self) {
  PresentConnection* present = &self->present;

  xcb_generic_event_t* event;
  while ((event = xcb_poll_for_event(present->connection)) != nullptr) {
    uint8_t type = event->response_type & ~0x80;
    if (type == 0) {
      handle_error(self, reinterpret_cast<xcb_generic_error_t*>(event));
    } else if (type == XCB_GE_GENERIC) {
      xcb_ge_generic_event_t* generic_event =
          reinterpret_cast<xcb_ge_generic_event_t*>(event);
      if (generic_event->extension == present->opcode &&
          generic_event->event_type == XCB_PRESENT_COMPLETE_NOTIFY) {
        handle_complete_notify(
            self,
            reinterpret_cast<xcb_present_complete_notify_event_t*>(event));
      }
    }
    free(event);
  }
}

static void check_timeout(FlX11Vsync* self) {
  g_mutex_lock(&self->shared.mutex);
  gint64 frame_interval_ns = self->shared.frame_interval_ns;
  intptr_t baton = 0;
  if (self->shared.baton != 0 &&
      get_time_ns() >= self->shared.baton_time_ns +
                           kVblankTimeoutFrames * frame_interval_ns) {
    baton = take_baton(&self->shared);
  }
  g_mutex_unlock(&self->shared.mutex);

  if (baton == 0) {
    return;
  }

  // A vblank reported for the request later is stale.
  self->present.serial = 0;
  complete_on_timer(self, baton, frame_interval_ns);
}

static gpointer present_thread_cb(gpointer user_data) {
  FlX11Vsync* self = static_cast<FlX11Vsync*>(user_data);
  PresentConnection* present = &self->present;

  struct pollfd fds[2] = {
      {.fd = xcb_get_file_descriptor(present->connection), .events = POLLIN},
      {.fd = self->wake_fd, .events = POLLIN}};

  while (TRUE) {
    g_mutex_lock(&self->shared.mutex);
    gboolean use_present = self->shared.use_present;
    xcb_window_t window =
        self->shared.window != XCB_NONE ? self->shared.window : present->root;
    gboolean waiting = self->shared.baton != 0;
    gint64 deadline_ns = self->shared.baton_time_ns +
                         kVblankTimeoutFrames * self->shared.frame_interval_ns;
    g_mutex_unlock(&self->shared.mutex);

    if (!use_present) {
      break;
    }

    if (window != present->window) {
      select_window(present, window);
    }
    if (waiting && present->serial == 0) {
      request_vblank(present);
    }
    xcb_flush(present->connection);

    int timeout_ms = -1;
    if (waiting) {
      timeout_ms = MAX(deadline_ns - get_time_ns(), 0) / 1000000 + 1;
    }
    poll(fds, G_N_ELEMENTS(fds), timeout_ms);

    if (fds[1].revents & POLLIN) {
      eventfd_t value;
      eventfd_read(self->wake_fd, &value);
    }

    process_events(self);

    if (xcb_connection_has_error(present->connection)) {
      fall_back_to_timer(self);
      break;
    }

    check_timeout(self);
  }

  return nullptr;
}

static gboolean has_extension(xcb_connection_t* connection, const char* name) {
  xcb_query_extension_reply_t* reply = xcb_query_extension_reply(
      connection, xcb_query_extension(connection, strlen(name), name), nullptr);
  gboolean result = reply != nullptr && reply->present;
  free(reply);
  return result;
}

static gboolean start_present(FlX11Vsync* self, const gchar* display_name) {
  PresentConnection* present = &self->present;

  // A separate connection is used so it can be waited on by the Present thread,
  // and errors for windows that have been destroyed don't reach GDK, which
  // treats them as fatal.
  int screen_number = 0;
  present->connection = xcb_connect(display_name, &screen_number);
  if (xcb_connection_has_error(present->connection)) {
    return FALSE;
  }

  // The NVIDIA proprietary driver reports vblanks late and without times.
  if (has_extension(present->connection, "NV-GLX")) {
    return FALSE;
  }

  const xcb_query_extension_reply_t* extension =
      xcb_get_extension_data(present->connection, &xcb_present_id);
  if (extension == nullptr || !extension->present) {
    return FALSE;
  }
  present->opcode = extension->major_opcode;
  free(xcb_present_query_version_reply(
      present->connection,
      xcb_present_query_version(present->connection, XCB_PRESENT_MAJOR_VERSION,
                                XCB_PRESENT_MINOR_VERSION),
      nullptr));

  xcb_screen_iterator_t screens =
      xcb_setup_roots_iterator(xcb_get_setup(present->connection));
  for (int i = 0; i < screen_number && screens.rem > 0; i++) {
    xcb_screen_next(&screens);
  }
  if (screens.rem == 0) {
    return FALSE;
  }
  present->root = screens.data->root;

  self->wake_fd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
  if (self->wake_fd < 0) {
    return FALSE;
  }

  self->thread = g_thread_new("flutter-vsync", present_thread_cb, self);
  return TRUE;
}

static void fl_x11_vsync_dispose(GObject* object) {
  FlX11Vsync* self = FL_X11_VSYNC(object);

  fl_x11_vsync_stop(self);
  if (self->wake_fd >= 0) {
    close(self->wake_fd);
    self->wake_fd = -1;
  }
  g_clear_pointer(&self->present.connection, xcb_disconnect);
  g_clear_object(&self->display);

  G_OBJECT_CLASS(fl_x11_vsync_parent_class)->dispose(object);
}

static void fl_x11_vsync_finalize(GObject* object) {
  FlX11Vsync* self = FL_X11_VSYNC(object);

  g_mutex_clear(&self->shared.mutex);

  G_OBJECT_CLASS(fl_x11_vsync_parent_class)->finalize(object);
}

static void fl_x11_vsync_class_init(FlX11VsyncClass* klass) {
  GObjectClass* object_class = G_OBJECT_CLASS(klass);
  object_class->dispose = fl_x11_vsync_dispose;
  object_class->finalize = fl_x11_vsync_finalize;
}

static void fl_x11_vsync_init(FlX11Vsync* self) {
  g_mutex_init(&self->shared.mutex);
  self->shared.frame_interval_ns = kDefaultFrameIntervalNanoseconds;
  self->wake_fd = -1;
}

FlX11Vsync* fl_x11_vsync_new(GdkDisplay* display,
                             FlX11VsyncCallback callback,
                             gpointer user_data) {
  if (display == nullptr || !GDK_IS_X11_DISPLAY(display)) {
    return nullptr;
  }

  FlX11Vsync* self =
      FL_X11_VSYNC(g_object_new(fl_x11_vsync_get_type(), nullptr));
  self->display = GDK_DISPLAY(g_object_ref(display));
  self->callback = callback;
  self->callback_data = user_data;
  self->phase_ns = get_time_ns();
  self->shared.use_present = start_present(self, gdk_display_get_name(display));
  return self;
}

void fl_x11_vsync_set_window(FlX11Vsync* self, GdkWindow* window) {
  g_return_if_fail(FL_IS_X11_VSYNC(self));
  g_return_if_fail(GDK_IS_WINDOW(window));

  if (gdk_window_get_window_type(window) == GDK_WINDOW_OFFSCREEN) {
    return;
  }

  GdkMonitor* monitor =
      gdk_display_get_monitor_at_window(self->display, window);
  int refresh_rate_mhz =
      monitor != nullptr ? gdk_monitor_get_refresh_rate(monitor) : 0;

  g_mutex_lock(&self->shared.mutex);
  self->shared.window = gdk_x11_window_get_xid(window);
  if (refresh_rate_mhz > 0) {
    self->shared.frame_interval_ns =
        kNanosecondsPerSecond * 1000 / refresh_rate_mhz;
  }
  g_mutex_unlock(&self->shared.mutex);

  wake(self);
}

void fl_x11_vsync_wait(FlX11Vsync* self, intptr_t baton) {
  g_return_if_fail(FL_IS_X11_VSYNC(self));
  g_return_if_fail(baton != 0);

  g_mutex_lock(&self->shared.mutex);
  if (!self->shared.use_present) {
    gint64 frame_interval_ns = self->shared.frame_interval_ns;
    g_mutex_unlock(&self->shared.mutex);
    complete_on_timer(self, baton, frame_interval_ns);
    return;
  }
  self->shared.baton = baton;
  self->shared.baton_time_ns = get_time_ns();
  g_mutex_unlock(&self->shared.mutex);

  wake(self);
}

void fl_x11_vsync_stop(FlX11Vsync* self) {
  g_return_if_fail(FL_IS_X11_VSYNC(self));

  g_mutex_lock(&self->shared.mutex);
  self->shared.use_present = FALSE;
  g_mutex_unlock(&self->shared.mutex);

  if (self->thread != nullptr) {
    wake(self);
    g_thread_join(self->thread);
    self->thread = nullptr;
  }

  fall_back_to_timer(self);
}
