/* A few changes to QEMU's window, without changing QEMU: this is loaded into it with
 * LD_PRELOAD, and gets in between when QEMU sets up its window with GTK.
 *
 * - The button that closes the window leaves the game properly, so that it can save.
 *   For that, it sends a signal to gamepad.c, which tells the machine (BTW_GAMEPAD).
 * - As soon as the game is being left, the window disappears. The machine still needs a
 *   few seconds to save and turn itself off. gamepad.c sends SIGUSR2 for this.
 * - The picture keeps its shape (BTW_PICTURE). In full screen, black bars fill the rest;
 *   QEMU would stretch it. A window gets the shape of the picture instead, also after
 *   somebody changes its size.
 * - The title is just the name of the game, and the window starts with the size in
 *   BTW_WINDOW.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void *window;
unsigned long g_signal_connect_data(void *, const char *, void (*)(void), void *, void *, int);

/* GTK and GLib are already there, QEMU brought them */
static void *from(const char *library, const char *name) {
  void *lib = dlopen(library, RTLD_LAZY | RTLD_NOLOAD);
  return lib ? dlsym(lib, name) : NULL;
}
#define GTK(name) from("libgtk-3.so.0", name)
#define GLIB(name) from("libglib-2.0.so.0", name)

static int give_up(void *unused) {
  (void)unused;
  raise(SIGTERM); /* QEMU then ends in an orderly way */
  return 0;
}

static int leave(void *unused) {
  static int leaving;
  void (*hide)(void *) = GTK("gtk_widget_hide");
  unsigned (*later)(unsigned, int (*)(void *), void *) = GLIB("g_timeout_add_seconds");
  (void)unused;
  if (leaving++) return 1;
  if (hide) hide(window);
  if (later) later(15, give_up, NULL); /* nobody could close it any more */
  return 1;
}

static int close_button(void *widget, void *event, void *unused) {
  const char *gamepad = getenv("BTW_GAMEPAD");
  (void)widget; (void)event; (void)unused;
  if (gamepad && atoi(gamepad) > 1 && kill(atoi(gamepad), SIGUSR1) == 0) leave(NULL);
  return 1;
}

/* The margins around everything in the window are the bars. */
static void *content;
static int bars[2]; /* at the left and right, at the top and bottom */

static int set_bars(void *unused) {
  static const char *side[4] = {"gtk_widget_set_margin_start", "gtk_widget_set_margin_end",
                                "gtk_widget_set_margin_top", "gtk_widget_set_margin_bottom"};
  (void)unused;
  for (int i = 0; i < 4; i++) {
    void (*set)(void *, int) = GTK(side[i]);
    if (set) set(content, bars[i / 2]);
  }
  return 0;
}

/* A window on the desktop: not maximized, in full screen, or at the edge of the screen */
static int is_free(void) {
  void *(*get)(void *) = GTK("gtk_widget_get_window");
  unsigned (*state)(void *) = from("libgdk-3.so.0", "gdk_window_get_state");
  void *surface = get ? get(window) : NULL;
  /* GDK_WINDOW_STATE_WITHDRAWN, ICONIFIED, MAXIMIZED, FULLSCREEN, TILED, and TILED at the
     top, right, bottom, left (what is between those says where the size can be changed) */
  return surface && state && !(state(surface) & (1 | 2 | 4 | 16 | 1 << 8 | 1 << 9 | 1 << 11 | 1 << 13 | 1 << 15));
}

/* Take the bars away from a window by making it smaller, once its size stays the same. This
 * may need a few tries: at first QEMU doesn't allow less than 640x480. */
static int fitting, tries;
static int fit(void *unused) {
  static int last[2];
  void (*size)(void *, int *, int *) = GTK("gtk_window_get_size");
  void (*resize)(void *, int, int) = GTK("gtk_window_resize");
  int now[2] = {0, 0};
  if (!size || !resize || (!bars[0] && !bars[1]) || !is_free() || ++tries > 200) return fitting = 0;
  size(window, &now[0], &now[1]);
  if (now[0] == last[0] && now[1] == last[1]) {
    resize(window, now[0] - 2 * bars[0], now[1] - 2 * bars[1]);
    bars[0] = bars[1] = 0;
    set_bars(unused);
  }
  last[0] = now[0]; last[1] = now[1];
  return 1;
}

static void new_size(void *widget, const int *place /* x, y, width, height */, void *unused) {
  const char *picture = getenv("BTW_PICTURE");
  unsigned (*soon)(int (*)(void *), void *) = GLIB("g_idle_add");
  unsigned (*later)(unsigned, int (*)(void *), void *) = GLIB("g_timeout_add");
  static int before[2];
  int w, h, x = 0, y = 0, width = place[2] + 2 * bars[0], height = place[3] + 2 * bars[1];
  (void)widget; (void)unused;
  if (!picture || sscanf(picture, "%dx%d", &w, &h) != 2 || w < 1 || h < 1 || !soon) return;
  if (width * h > height * w) x = (width - height * w / h) / 2;
  else y = (height - width * h / w) / 2;
  if (x < 2) x = 0;
  if (y < 2) y = 0;
  if (width != before[0] || height != before[1]) tries = 0;
  before[0] = width; before[1] = height;
  if ((x || y) && !fitting && later) { fitting = 1; later(100, fit, NULL); }
  if (x == bars[0] && y == bars[1]) return;
  bars[0] = x; bars[1] = y;
  soon(set_bars, NULL);
}

static int keep_shape(void *unused) {
  void *(*child)(void *) = GTK("gtk_bin_get_child");
  void *(*new_style)(void) = GTK("gtk_css_provider_new");
  int (*load)(void *, const char *, long, void *) = GTK("gtk_css_provider_load_from_data");
  void (*add)(void *, void *, unsigned) = GTK("gtk_style_context_add_provider_for_screen");
  void *(*screen)(void) = from("libgdk-3.so.0", "gdk_screen_get_default");
  void (*again)(void *) = GTK("gtk_widget_queue_resize");
  void *style;
  (void)unused;
  if (!child || !new_style || !load || !add || !screen || !again || !(content = child(window))) return 0;
  style = new_style();
  load(style, "window { background: black; }", -1, NULL);
  add(screen(), style, 600);
  g_signal_connect_data(content, "size-allocate", (void (*)(void))new_size, NULL, NULL, 0);
  again(content);
  return 0;
}

unsigned long g_signal_connect_data(void *object, const char *signal, void (*handler)(void), void *data,
                                    void *destroy, int flags) {
  unsigned long (*real)(void *, const char *, void (*)(void), void *, void *, int) =
      dlsym(RTLD_NEXT, "g_signal_connect_data");
  if (!real) real = from("libgobject-2.0.so.0", "g_signal_connect_data");
  if (!window && !strcmp(signal, "delete-event")) {
    unsigned (*on_signal)(int, int (*)(void *), void *) = GLIB("g_unix_signal_add");
    unsigned (*soon)(int (*)(void *), void *) = GLIB("g_idle_add");
    void (*set_size)(void *, int, int) = GTK("gtk_window_resize");
    const char *size = getenv("BTW_WINDOW");
    int w, h;
    window = object;
    if (on_signal) on_signal(SIGUSR2, leave, NULL);
    if (soon) soon(keep_shape, NULL); /* when the window is complete */
    if (set_size && size && sscanf(size, "%dx%d", &w, &h) == 2) set_size(window, w, h);
    if (getenv("BTW_GAMEPAD")) handler = (void (*)(void))close_button;
  }
  return real(object, signal, handler, data, destroy, flags);
}

void gtk_window_set_title(void *object, const char *title) {
  void (*real)(void *, const char *) = GTK("gtk_window_set_title");
  if (real) real(object, object == window && getenv("BTW_TITLE") ? getenv("BTW_TITLE") : title);
}
