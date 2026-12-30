/* Sends what a gamepad does to controls.c inside the Android machine.
 *
 *   gamepad SOCKET      (a serial line of QEMU: -chardev socket -serial)
 *
 * Any gamepad that Linux knows works, and it can be plugged in or switched on later.
 * While the game runs, nothing else gets to see it.
 *
 * It also passes on when the game is being left, in both directions: SIGUSR1 leaves the
 * game (the button that closes the window), and when the machine says that it is going to
 * turn itself off, QEMU gets SIGUSR2, which makes window.c hide the window.
 */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define DEAD 0.24     /* ignore small stick movements */
#define QUIT 1.0      /* seconds to hold Start and Select */
#define DEVICES 64

static struct pad {
  int fd, right_x, right_y, has_trigger;
  double min[ABS_CNT], max[ABS_CNT], axis[ABS_CNT];
  int button[KEY_CNT];
} pads[DEVICES];

static volatile sig_atomic_t leave;
static void on_leave(int sig) { (void)sig; leave = 1; }

/* Only if QEMU does something with that signal; otherwise it would end at once. */
static void hide_window(int machine) {
  struct ucred qemu;
  socklen_t size = sizeof qemu;
  char path[40], line[128];
  unsigned long long caught = 0;
  if (getsockopt(machine, SOL_SOCKET, SO_PEERCRED, &qemu, &size) < 0) return;
  snprintf(path, sizeof path, "/proc/%d/status", (int)qemu.pid);
  FILE *f = fopen(path, "r");
  if (!f) return;
  while (fgets(line, sizeof line, f)) if (sscanf(line, "SigCgt: %llx", &caught) == 1) break;
  fclose(f);
  if (caught >> (SIGUSR2 - 1) & 1) kill(qemu.pid, SIGUSR2);
}

static double now(void) {
  struct timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return t.tv_sec + t.tv_nsec / 1e9;
}

static int has(const unsigned char *bits, int n) { return bits[n / 8] >> (n % 8) & 1; }

static void look_for_gamepads(void) {
  for (int i = 0; i < DEVICES; i++) {
    unsigned char keys[KEY_CNT / 8 + 1] = {0}, axes[ABS_CNT / 8 + 1] = {0};
    char path[32], name[80] = "";
    struct pad *p = &pads[i];
    if (p->fd > 0) continue;
    snprintf(path, sizeof path, "/dev/input/event%d", i);
    int fd = open(path, O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) continue; /* only gamepads can be opened without being root */
    ioctl(fd, EVIOCGBIT(EV_KEY, sizeof keys), keys);
    ioctl(fd, EVIOCGBIT(EV_ABS, sizeof axes), axes);
    if (!has(keys, BTN_GAMEPAD) || !has(axes, ABS_X) || ioctl(fd, EVIOCGRAB, 1) < 0) { close(fd); continue; }
    memset(p, 0, sizeof *p);
    p->fd = fd;
    for (int a = 0; a < ABS_CNT; a++) {
      struct input_absinfo info;
      p->max[a] = 1;
      if (!has(axes, a) || ioctl(fd, EVIOCGABS(a), &info) < 0) continue;
      p->min[a] = info.minimum; p->max[a] = info.maximum; p->axis[a] = info.value;
    }
    /* The right stick is on RX and RY, and the triggers on Z and RZ; some gamepads
       have the right stick on Z and RZ instead. */
    int usual = has(axes, ABS_RX) && has(axes, ABS_RY);
    p->right_x = usual ? ABS_RX : ABS_Z; p->right_y = usual ? ABS_RY : ABS_RZ;
    p->has_trigger = usual && has(axes, ABS_RZ);
    ioctl(fd, EVIOCGNAME(sizeof name - 1), name);
    fprintf(stderr, "gamepad: %s\n", name);
  }
}

/* -1 to 1 */
static double place(const struct pad *p, int axis) {
  double range = p->max[axis] - p->min[axis];
  return range > 0 ? 2 * (p->axis[axis] - p->min[axis]) / range - 1 : 0;
}

/* Both axes of a stick, -100 to 100, 0 0 while it rests */
static void stick(const struct pad *p, int ax, int ay, signed char *x, signed char *y) {
  double fx = place(p, ax), fy = place(p, ay), len = hypot(fx, fy);
  if (len < DEAD) return;
  double k = fmin(1, (len - DEAD) / (0.95 - DEAD)) / len * 100;
  *x = (signed char)lround(fx * k); *y = (signed char)lround(fy * k);
}

int main(int argc, char **argv) {
  struct sockaddr_un to = {.sun_family = AF_UNIX};
  double looked = -10, sent = 0, held = 0;
  unsigned char last[8] = {0};
  if (argc != 2) { fprintf(stderr, "Usage: gamepad SOCKET\n"); return 2; }
  signal(SIGPIPE, SIG_DFL);
  signal(SIGUSR1, on_leave);
  snprintf(to.sun_path, sizeof to.sun_path, "%s", argv[1]);
  int out = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  for (int tries = 0; connect(out, (struct sockaddr *)&to, sizeof to) < 0; tries++) {
    if (tries > 100) { perror("gamepad"); return 1; }
    usleep(100000);
  }
  for (;;) {
    struct pollfd fds[DEVICES + 1] = {{.fd = out, .events = POLLIN}};
    int which[DEVICES + 1], n = 1;
    double t = now();
    if (t - looked > 1) { look_for_gamepads(); looked = t; }
    for (int i = 0; i < DEVICES; i++) if (pads[i].fd > 0) {
      fds[n] = (struct pollfd){.fd = pads[i].fd, .events = POLLIN}; which[n++] = i;
    }
    poll(fds, n, 100);
    if (fds[0].revents) {
      char said[64];
      ssize_t got = read(out, said, sizeof said);
      if (got <= 0 && errno != EINTR) return 0; /* the machine was turned off */
      if (got > 0 && memchr(said, 'Q', got)) hide_window(out);
    }
    for (int i = 1; i < n; i++) if (fds[i].revents) {
      struct pad *p = &pads[which[i]];
      struct input_event e[64];
      ssize_t got = read(p->fd, e, sizeof e);
      if (got < 0 && errno != EAGAIN) { close(p->fd); memset(p, 0, sizeof *p); continue; } /* unplugged */
      for (int j = 0; j < got / (ssize_t)sizeof e[0]; j++) {
        if (e[j].type == EV_ABS && e[j].code < ABS_CNT) p->axis[e[j].code] = e[j].value;
        if (e[j].type == EV_KEY && e[j].code < KEY_CNT) p->button[e[j].code] = e[j].value;
      }
    }

    signed char s[4] = {0};
    int cross = 0, buttons = 0, both = 0;
    for (int i = 0; i < DEVICES; i++) if (pads[i].fd > 0) {
      struct pad *p = &pads[i];
      const int *b = p->button;
      stick(p, ABS_X, ABS_Y, &s[0], &s[1]);
      stick(p, p->right_x, p->right_y, &s[2], &s[3]);
      cross |= (p->axis[ABS_HAT0X] < 0 || b[BTN_DPAD_LEFT]) | (p->axis[ABS_HAT0X] > 0 || b[BTN_DPAD_RIGHT]) << 1 |
               (p->axis[ABS_HAT0Y] < 0 || b[BTN_DPAD_UP]) << 2 | (p->axis[ABS_HAT0Y] > 0 || b[BTN_DPAD_DOWN]) << 3;
      if (b[BTN_TR] || b[BTN_TR2] || (p->has_trigger && place(p, ABS_RZ) > -0.4)) buttons |= 1;
      if (b[BTN_SOUTH]) buttons |= 2;
      if (b[BTN_EAST] || (b[BTN_START] && !b[BTN_SELECT])) buttons |= 4;
      if (b[BTN_START] && b[BTN_SELECT]) both = 1;
    }
    t = now();
    if (!both) held = 0;
    else if (!held) held = t;
    else if (t - held > QUIT) buttons |= 8;
    if (leave) buttons |= 8;

    unsigned char m[8] = {0xA5, s[0], s[1], s[2], s[3], cross, buttons, 0x11};
    for (int i = 0; i < 7; i++) m[7] += m[i];
    /* At most 200 a second, and one now and then even if nothing changed */
    if (memcmp(m, last, sizeof m) ? t - sent > 0.005 : t - sent > 0.5) {
      if (write(out, m, sizeof m) != sizeof m) return 0;
      memcpy(last, m, sizeof m); sent = t;
    }
    if (memcmp(m, last, sizeof m)) usleep(2000);
  }
}
