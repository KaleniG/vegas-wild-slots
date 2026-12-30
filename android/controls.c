/* Mouse, keyboard and gamepad for games that only know a touchscreen.
 *
 * Runs inside the Android machine. It takes over QEMU's keyboard and mouse, gets the
 * gamepad from gamepad.c over a serial line, and touches the screen where the cursor is.
 * The game itself is not changed.
 *
 * Built without a C library, so that any 32-bit x86 Linux can run it:
 *   gcc -m32 -O2 -static -nostdlib -ffreestanding -fno-stack-protector -fno-pic -no-pie
 */
/* The headers of the kernel ask for these of the C library, and need only this. */
#define _SYS_TIME_H 1
#define _SYS_TYPES_H 1
#define _SYS_IOCTL_H 1
struct timeval { long tv_sec, tv_usec; };
#include <linux/ioctl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <linux/poll.h>

/* ── the few system calls this needs (32-bit x86) ─────────────────────────── */
static int sys(int nr, long a, long b, long c) {
  int ret;
  __asm__ volatile("int $0x80" : "=a"(ret) : "a"(nr), "b"(a), "c"(b), "d"(c) : "memory");
  return ret;
}
#define O_RDWR 2
#define O_NONBLOCK 04000
static int open_(const char *path, int flags) { return sys(5, (long)path, flags, 0); }
static int close_(int fd) { return sys(6, fd, 0, 0); }
static int read_(int fd, void *buf, int n) { return sys(3, fd, (long)buf, n); }
static int write_(int fd, const void *buf, int n) { return sys(4, fd, (long)buf, n); }
static int ioctl_(int fd, unsigned long req, long arg) { return sys(54, fd, (long)req, arg); }
static int poll_(struct pollfd *fds, int n, int ms) { return sys(168, (long)fds, n, ms); }
static void exit_(int code) { sys(1, code, 0, 0); for (;;) {} }

/* The kernel's 32-bit event, whatever the headers say. */
struct event { unsigned sec, usec; unsigned short type, code; int value; };

static unsigned now(void) { /* milliseconds */
  struct { int sec, nsec; } t;
  sys(265, 1 /* CLOCK_MONOTONIC */, (long)&t, 0);
  return (unsigned)t.sec * 1000u + (unsigned)t.nsec / 1000000u;
}

void *memset(void *p, int c, unsigned n) { char *d = p; while (n--) *d++ = c; return p; }

#define SIZE 32767          /* range of the touchscreen, both ways */
static int asp_w = 1280, asp_h = 720;

/* ── output ────────────────────────────────────────────────────────────────── */
static int touch_fd, keys_fd, mouse_fd;
static void emit(int fd, int type, int code, int value) {
  struct event e = {0, 0, type, code, value};
  write_(fd, &e, sizeof e);
}

enum { TOUCHSCREEN, KEYS, CURSOR };
static int make_device(const char *name, int kind) {
  int fd = open_("/dev/uinput", O_RDWR | O_NONBLOCK), i;
  static struct uinput_user_dev d;
  if (fd < 0) exit_(1);
  memset(&d, 0, sizeof d);
  for (i = 0; name[i]; i++) d.name[i] = name[i];
  d.id.bustype = BUS_VIRTUAL;
  d.id.vendor = 0x1; d.id.product = 1 + kind;
  ioctl_(fd, UI_SET_EVBIT, EV_KEY);
  if (kind == TOUCHSCREEN) {
    static const int axes[] = {ABS_MT_SLOT, ABS_MT_TRACKING_ID, ABS_MT_POSITION_X, ABS_MT_POSITION_Y};
    ioctl_(fd, UI_SET_EVBIT, EV_ABS);
    ioctl_(fd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
    ioctl_(fd, UI_SET_KEYBIT, BTN_TOUCH);
    for (i = 0; i < 4; i++) ioctl_(fd, UI_SET_ABSBIT, axes[i]);
    d.absmax[ABS_MT_SLOT] = 3;
    d.absmax[ABS_MT_TRACKING_ID] = 65535;
    d.absmax[ABS_MT_POSITION_X] = SIZE;
    d.absmax[ABS_MT_POSITION_Y] = SIZE;
  } else if (kind == CURSOR) {
    ioctl_(fd, UI_SET_EVBIT, EV_REL);
    ioctl_(fd, UI_SET_RELBIT, REL_X); ioctl_(fd, UI_SET_RELBIT, REL_Y);
    ioctl_(fd, UI_SET_KEYBIT, BTN_LEFT);
  } else {
    static const int keys[] = {KEY_BACK, KEY_VOLUMEUP, KEY_VOLUMEDOWN};
    for (i = 0; i < 3; i++) ioctl_(fd, UI_SET_KEYBIT, keys[i]);
  }
  write_(fd, &d, sizeof d);
  if (ioctl_(fd, UI_DEV_CREATE, 0) < 0) exit_(1);
  return fd;
}

struct finger { int down, x, y, sent_down, sent_x, sent_y; };
enum { POINT, FINGERS };
static struct finger finger[FINGERS];

static void send_fingers(void) {
  static int next_id = 1;
  int i, changed = 0, any = 0;
  for (i = 0; i < FINGERS; i++) {
    struct finger *f = &finger[i];
    any |= f->down;
    if (f->down == f->sent_down && (!f->down || (f->x == f->sent_x && f->y == f->sent_y))) continue;
    emit(touch_fd, EV_ABS, ABS_MT_SLOT, i);
    if (f->down != f->sent_down) emit(touch_fd, EV_ABS, ABS_MT_TRACKING_ID, f->down ? next_id++ & 0xffff : -1);
    if (f->down) {
      emit(touch_fd, EV_ABS, ABS_MT_POSITION_X, f->x);
      emit(touch_fd, EV_ABS, ABS_MT_POSITION_Y, f->y);
    }
    f->sent_down = f->down; f->sent_x = f->x; f->sent_y = f->y;
    changed = 1;
  }
  if (changed) {
    emit(touch_fd, EV_KEY, BTN_TOUCH, any);
    emit(touch_fd, EV_SYN, SYN_REPORT, 0);
  }
}

static void press_key(int code) {
  emit(keys_fd, EV_KEY, code, 1); emit(keys_fd, EV_SYN, SYN_REPORT, 0);
  emit(keys_fd, EV_KEY, code, 0); emit(keys_fd, EV_SYN, SYN_REPORT, 0);
}

/* ── input ─────────────────────────────────────────────────────────────────── */
enum { NONE, KEYBOARD, MOUSE };
#define DEVICES 32
static struct { int fd, kind, min[ABS_CNT], max[ABS_CNT]; } dev[DEVICES];

static struct { int up, down, left, right, press, ctrl; } key;
static struct { int x, y, left, right, moved; } mouse = {SIZE / 2, SIZE / 2, 0, 0, 0};
static struct { int tap, back, x, y; } pad;

static int has(const unsigned char *bits, int n) { return bits[n / 8] >> (n % 8) & 1; }

static void look_for_devices(void) {
  int i;
  for (i = 0; i < DEVICES; i++) {
    static unsigned char keys[KEY_CNT / 8 + 1], axes[ABS_CNT / 8 + 1];
    char path[24] = "/dev/input/event", name[8];
    int fd, n = 16, a;
    if (dev[i].kind != NONE) continue;
    if (i >= 10) path[n++] = '0' + i / 10;
    path[n++] = '0' + i % 10; path[n] = 0;
    if ((fd = open_(path, O_RDWR | O_NONBLOCK)) < 0) continue;
    memset(keys, 0, sizeof keys); memset(axes, 0, sizeof axes); memset(name, 0, sizeof name);
    ioctl_(fd, EVIOCGNAME(sizeof name - 1), (long)name);
    ioctl_(fd, EVIOCGBIT(EV_KEY, sizeof keys), (long)keys);
    ioctl_(fd, EVIOCGBIT(EV_ABS, sizeof axes), (long)axes);
    if (name[0] == 'B' && name[1] == 'T' && name[2] == 'W') { close_(fd); continue; } /* ours */
    if (has(keys, BTN_LEFT) && has(axes, ABS_X)) dev[i].kind = MOUSE;
    else if (has(keys, KEY_W) && has(keys, KEY_SPACE)) dev[i].kind = KEYBOARD;
    else { close_(fd); continue; }
    for (a = 0; a < ABS_CNT; a++) {
      struct input_absinfo info;
      dev[i].min[a] = 0; dev[i].max[a] = 1;
      if (has(axes, a) && ioctl_(fd, EVIOCGABS(a), (long)&info) >= 0) {
        dev[i].min[a] = info.minimum; dev[i].max[a] = info.maximum;
      }
    }
    ioctl_(fd, EVIOCGRAB, 1); /* Android itself doesn't get to see it */
    dev[i].fd = fd;
  }
}

static int scale(int d, int axis, int v, int lo, int hi) {
  int min = dev[d].min[axis], range = dev[d].max[axis] - min;
  if (range <= 0) return lo;
  return lo + (int)((float)(v - min) * (float)(hi - lo) / (float)range);
}

static int line_fd = -1;

/* The script around this one saves and turns off; the window can already go */
static void quit(void) {
  if (line_fd >= 0) write_(line_fd, "Q", 1);
  exit_(42);
}

static void handle(int d, struct event *e) {
  int v = e->value;
  if (dev[d].kind == KEYBOARD && e->type == EV_KEY && v != 2) {
    switch (e->code) {
    case KEY_W: case KEY_UP: key.up = v; break;
    case KEY_S: case KEY_DOWN: key.down = v; break;
    case KEY_A: case KEY_LEFT: key.left = v; break;
    case KEY_D: case KEY_RIGHT: key.right = v; break;
    case KEY_SPACE: case KEY_ENTER: case KEY_KPENTER: key.press = v; break;
    case KEY_LEFTCTRL: case KEY_RIGHTCTRL: key.ctrl = v; break;
    case KEY_Q: if (v && key.ctrl) quit(); break;
    case KEY_ESC: case KEY_BACKSPACE: if (v) press_key(KEY_BACK); break;
    case KEY_VOLUMEUP: case KEY_VOLUMEDOWN: if (v) press_key(e->code); break;
    }
  } else if (dev[d].kind == MOUSE) {
    if (e->type == EV_ABS && e->code == ABS_X) mouse.x = scale(d, ABS_X, v, 0, SIZE);
    if (e->type == EV_ABS && e->code == ABS_Y) mouse.y = scale(d, ABS_Y, v, 0, SIZE);
    if (e->type == EV_KEY && e->code == BTN_LEFT) mouse.left = v;
    if (e->type == EV_KEY && e->code == BTN_RIGHT) mouse.right = v;
  }
}

/* The gamepad: gamepad.c, outside of this machine, sends what it does as 8 bytes over
 * a serial line: a mark, both sticks, the cross and the buttons, and a checksum. */
static void open_line(void) {
  struct { unsigned iflag, oflag, cflag, lflag; unsigned char line, cc[19]; } raw;
  line_fd = open_("/dev/ttyS1", O_RDWR | O_NONBLOCK);
  if (line_fd < 0) return;
  memset(&raw, 0, sizeof raw);
  raw.cflag = 0x1002 | 0x30 | 0x80 | 0x800; /* 115200 baud, 8 bits, read, no modem */
  ioctl_(line_fd, 0x5402 /* TCSETS */, (long)&raw);
}

static void read_gamepad(void) {
  static unsigned char b[8], buf[64];
  int got = read_(line_fd, buf, sizeof buf), i, j;
  for (i = 0; i < got; i++) {
    unsigned char sum = 0x11;
    int back;
    /* The last 8 bytes; it is a message if both the mark and the checksum are right */
    for (j = 0; j < 7; j++) sum += b[j] = b[j + 1];
    b[7] = buf[i];
    if (b[0] != 0xA5 || sum != b[7]) continue;
    /* The cross, or the left stick pushed at least halfway */
    pad.x = (b[5] >> 1 & 1) - (b[5] & 1); pad.y = (b[5] >> 3 & 1) - (b[5] >> 2 & 1);
    if (!pad.x) pad.x = ((signed char)b[1] > 50) - ((signed char)b[1] < -50);
    if (!pad.y) pad.y = ((signed char)b[2] > 50) - ((signed char)b[2] < -50);
    pad.tap = (b[6] | b[6] >> 1) & 1;
    back = b[6] >> 2 & 1;
    if (back && !pad.back) press_key(KEY_BACK);
    pad.back = back;
    if (b[6] >> 3 & 1) quit();
  }
}

static int number(const char *s) { int n = 0; while (*s >= '0' && *s <= '9') n = n * 10 + *s++ - '0'; return n ? n : 1; }
static int limit(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

/* The arrow keys and the gamepad's cross move Android's own cursor, so that you see where you are. Android
 * doesn't say where that is, but it starts in the middle, and up to 500 pixels a second it
 * moves exactly as far as it is told to. */
static int cursor_x, cursor_y;
static void move_cursor(unsigned t) {
  static unsigned moved, since;
  int step, x, y, dx = pad.x + key.right - key.left, dy = pad.y + key.down - key.up;
  if (!dx && !dy) { since = 0; return; }
  if (!since) since = t;
  if (t - moved < 10) return;
  moved = t;
  step = t - since < 150 ? 1 : t - since < 400 ? 2 : 4;
  if (dx && dy && step > 3) step = 3;
  x = limit(cursor_x + dx * step, 0, asp_w - 1); y = limit(cursor_y + dy * step, 0, asp_h - 1);
  emit(mouse_fd, EV_REL, REL_X, x - cursor_x); emit(mouse_fd, EV_REL, REL_Y, y - cursor_y);
  emit(mouse_fd, EV_SYN, SYN_REPORT, 0);
  cursor_x = x; cursor_y = y;
  mouse.x = x * (SIZE / asp_w) + x * (SIZE % asp_w) / asp_w; mouse.y = y * (SIZE / asp_h) + y * (SIZE % asp_h) / asp_h;
}

/* controls WIDTH HEIGHT: the size of the screen, for its shape */
__asm__(".globl _start\n_start: mov %esp, %eax\n and $-16, %esp\n sub $12, %esp\n push %eax\n call start\n");
__attribute__((used)) void start(char **stack) {
  unsigned looked = 0;
  int i;
  if ((long)stack[0] == 3) { asp_w = number(stack[2]); asp_h = number(stack[3]); }
  cursor_x = asp_w / 2; cursor_y = asp_h / 2;
  touch_fd = make_device("BTW touchscreen", TOUCHSCREEN);
  keys_fd = make_device("BTW keys", KEYS);
  mouse_fd = make_device("BTW cursor", CURSOR);
  open_line();
  for (;;) {
    struct pollfd p[DEVICES + 1];
    int which[DEVICES], n = 0;
    unsigned t = now();
    if (!looked || t - looked > 2000) { look_for_devices(); looked = t | 1; }
    for (i = 0; i < DEVICES; i++) if (dev[i].kind != NONE) {
      p[n].fd = dev[i].fd; p[n].events = POLLIN; p[n].revents = 0; which[n++] = i;
    }
    p[n].fd = line_fd; p[n].events = POLLIN; p[n].revents = 0;
    poll_(p, n + 1, 8);
    if (p[n].revents) read_gamepad();
    for (i = 0; i < n; i++) if (p[i].revents) {
      struct event e[32];
      int d = which[i], got = read_(dev[d].fd, e, sizeof e), j;
      if (got <= 0 && (p[i].revents & (POLLHUP | POLLERR))) {
        close_(dev[d].fd); dev[d].kind = NONE; continue;
      }
      for (j = 0; j < got / (int)sizeof e[0]; j++) handle(d, &e[j]);
    }
    t = now();

    move_cursor(t);
    finger[POINT].down = mouse.left || pad.tap || key.press;
    finger[POINT].x = mouse.x; finger[POINT].y = mouse.y;

    send_fingers();
  }
}
