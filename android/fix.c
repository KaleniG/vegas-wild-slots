/* Loaded into the game, between its engine and Android-x86's graphics library, which draws
 * plain areas without a texture (such as the sky behind a game) in black, whatever their color
 * should be. So this gives them a texture of a single white dot, which takes on any color.
 *
 * Pictures without transparency come out white or black in the same way; they get an extra
 * byte for each dot that says "not transparent".
 *
 * It also sets texture coordinates before the engine does so for the first time, because
 * without any, the library refuses to draw at all. */
extern void *dlsym(void *, const char *);
#define NEXT ((void *)-2) /* in 32-bit Android */
#define OURS __attribute__((visibility("default")))
#define TEXTURE_2D 0x0DE1
#define TEXTURE_BINDING_2D 0x8069
#define RGBA 0x1908
#define UNSIGNED_BYTE 0x1401
#define FLOAT 0x1406
#define NEAREST 0x2600

#define RGB 0x1907
#define UNPACK_ALIGNMENT 0x0CF5

typedef void (*fn_picture)(unsigned, int, int, int, int, int, unsigned, unsigned, const void *);
typedef void (*fn_enable)(unsigned);
typedef void (*fn_pointer)(int, unsigned, int, const void *);
typedef void (*fn_draw)(unsigned, int, int);
#define REAL(type, name) static type real; if (!real) real = (type)dlsym(NEXT, name)

static int plain;                /* the engine turned textures off */
static const float middle[128];  /* all zeros: one end of the white dot */
static struct { int size; unsigned type; int stride; const void *where; } coordinates = {2, FLOAT, 0, middle};

OURS void glTexCoordPointer(int size, unsigned type, int stride, const void *where) {
  REAL(fn_pointer, "glTexCoordPointer");
  coordinates.size = size; coordinates.type = type; coordinates.stride = stride; coordinates.where = where;
  real(size, type, stride, where);
}

OURS void glEnable(unsigned what) {
  REAL(fn_enable, "glEnable");
  if (what == TEXTURE_2D) plain = 0;
  real(what);
}

OURS void glDisable(unsigned what) {
  REAL(fn_enable, "glDisable");
  if (what == TEXTURE_2D) plain = 1;
  else real(what);
}

OURS void glTexImage2D(unsigned target, int level, int kept_as, int width, int height, int border,
                       unsigned format, unsigned type, const void *dots) {
  REAL(fn_picture, "glTexImage2D");
  static void *(*get_memory)(unsigned);
  static void (*free_memory)(void *);
  static void (*get)(unsigned, int *);
  const unsigned char *from = dots;
  unsigned char *copy, *to;
  int align = 4, line, x, y;

  if (!get_memory) {
    get = (void (*)(unsigned, int *))dlsym(NEXT, "glGetIntegerv");
    free_memory = (void (*)(void *))dlsym(NEXT, "free");
    get_memory = (void *(*)(unsigned))dlsym(NEXT, "malloc");
  }
  if (format != RGB || type != UNSIGNED_BYTE || !dots || width < 1 || height < 1 || width > 8192 || height > 8192 ||
      !(copy = get_memory((unsigned)(width * height * 4)))) {
    real(target, level, kept_as, width, height, border, format, type, dots);
    return;
  }
  get(UNPACK_ALIGNMENT, &align);
  line = (width * 3 + align - 1) / align * align;
  for (to = copy, y = 0; y < height; y++)
    for (x = 0; x < width; x++, to += 4) {
      to[0] = from[y * line + x * 3];
      to[1] = from[y * line + x * 3 + 1];
      to[2] = from[y * line + x * 3 + 2];
      to[3] = 255;
    }
  real(target, level, RGBA, width, height, border, RGBA, type, copy);
  free_memory(copy);
}

OURS void glDrawArrays(unsigned mode, int first, int count) {
  REAL(fn_draw, "glDrawArrays");
  static void (*bind)(unsigned, unsigned), (*get)(unsigned, int *), (*make)(int, unsigned *);
  static fn_picture fill;
  static void (*set)(unsigned, unsigned, int);
  static fn_pointer point;
  static unsigned (*is)(unsigned);
  static unsigned dot;
  static const unsigned white = 0xffffffff;
  int before = 0;

  if (!plain || first + count > 64) { real(mode, first, count); return; }
  if (!bind) {
    get = (void (*)(unsigned, int *))dlsym(NEXT, "glGetIntegerv");
    make = (void (*)(int, unsigned *))dlsym(NEXT, "glGenTextures");
    fill = (fn_picture)dlsym(NEXT, "glTexImage2D");
    set = (void (*)(unsigned, unsigned, int))dlsym(NEXT, "glTexParameteri");
    is = (unsigned (*)(unsigned))dlsym(NEXT, "glIsTexture");
    point = (fn_pointer)dlsym(NEXT, "glTexCoordPointer");
    bind = (void (*)(unsigned, unsigned))dlsym(NEXT, "glBindTexture");
  }
  get(TEXTURE_BINDING_2D, &before);
  if (!dot || !is(dot)) { /* the first time, and whenever Android took everything away */
    make(1, &dot);
    bind(TEXTURE_2D, dot);
    fill(TEXTURE_2D, 0, RGBA, 1, 1, 0, RGBA, UNSIGNED_BYTE, &white);
    set(TEXTURE_2D, 0x2800 /* smaller */, NEAREST);
    set(TEXTURE_2D, 0x2801 /* larger */, NEAREST);
  } else bind(TEXTURE_2D, dot);
  point(2, FLOAT, 0, middle);
  real(mode, first, count);
  point(coordinates.size, coordinates.type, coordinates.stride, coordinates.where);
  bind(TEXTURE_2D, before);
}
