/* Block Blast: fit the pieces on an 8 x 8 board, fill rows and columns to clear them.
 *
 * A port of the owner's Python game for the NumWorks (python/: bblogic.py, bbgfx.py, blockblast.py), drawing
 * the same screen rectangle for rectangle: its colours, its bevelled blocks, its fonts, crown and combo banner
 * (decoded by tools/gen.py into src/data.h), the same rules and the same keys. The Python's screen is 222
 * rows tall: here it is 12 rows down, on the same blue, in the middle of the 240 rows.
 *
 * Only what changes is drawn, as in the Python. Nothing runs while nothing moves: the game then sleeps in the
 * calculator's event loop until a key is pressed; the line about to clear shimmers, cleared cells flash, the
 * score counts up and the points pop up, each only while it lasts, 30 times a second at most.
 *
 * The best score is kept in blockblast.sav. Back or Home leaves. */
#include <eadk.h>
#include <stdbool.h>
#include <stdint.h>
#include "../../common/epsilon_app.h"
#ifdef NP_MODULE /* inside NumPlay: the launcher's files */
const uint8_t *np_file_read(const char *name, uint32_t *len);
bool np_file_write(const char *name, const void *data, uint32_t len);
#define ef_read np_file_read
#define ef_write np_file_write
#else
#include "../../common/epsilon_files.h"
#endif
#include "data.h"

#ifdef __ELF__ /* app name and API level, for the calculator's installer */
const char eadk_app_name[] __attribute__((section(".rodata.eadk_app_name"))) = "Block Blast";
const uint32_t eadk_api_level __attribute__((section(".rodata.eadk_api_level"))) = 0;
#endif

#define OY 12 /* the Python's screen, 222 rows, this far down */
#define SAVE_NAME "blockblast.sav"
#define FRAME 33 /* ms: 30 frames a second at most */
#define NONE 0xFFFFFFFFu
typedef uint32_t rgb; /* 0xRRGGBB, as the Python's colours */
#define BG 0x315190u
#define GAP 0x0E1B3Bu
#define EMP 0x172447u
#define WH 0xFFFFFFu
#define GOLD 0xFFCE54u
#define PNL 0x182548u

/* ------------------------------------------------------------------ the game's state (the Python's names) */
static uint8_t B[64];                /* 0, or a block's palette + 1 */
static int8_t PS[3] = {-1, -1, -1};  /* the three pieces: shape (-1: placed) */
static uint8_t PCOL[3];              /* and colour */
static int sel = -1, gx, gy, ph, cm, sn, V;
static uint32_t sc, sw, be, saved_be;
static uint64_t GH, HL, FR;          /* the piece's ghost, the lines it would clear, the cells under the popup */
static int DR[4], DZ;                /* the dimmed rectangle (DR[2] = 0: none), its dimming in % */
static bool pq;                      /* a popup is up (its rectangle is DR) */
static uint32_t now, po;             /* the time; when the popup goes (0: none) */
static uint64_t AN;                  /* cleared cells flashing */
static int ANs;
static uint32_t ANt, tp;
static int sl;                       /* digits of the score left to draw */
static char SD[12];                  /* the score's digits on screen */
static int SDn;
static int bx;

static uint32_t seed = 0x9E3779B9u;
static uint32_t rnd(void) {
  seed ^= seed << 13;
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return seed;
}
static int imin(int a, int b) { return a < b ? a : b; }
static int imax(int a, int b) { return a > b ? a : b; }
static int ctz(uint64_t m) { return __builtin_ctzll(m); }
static int str(char *o, uint32_t v) {
  char t[10];
  int n = 0;
  do t[n++] = (char)('0' + v % 10); while (v /= 10);
  for (int i = 0; i < n; i++) o[i] = t[n - 1 - i];
  o[n] = 0;
  return n;
}

/* ------------------------------------------------------------------ drawing */
/* kandinsky's fill_rect: a negative size goes the other way, all is cut to the 320 x 222 screen */
static void F(int x, int y, int w, int h, rgb c) {
  if (w < 0) x += w, w = -w;
  if (h < 0) y += h, h = -h;
  if (x < 0) w += x, x = 0;
  if (y < 0) h += y, y = 0;
  if (x + w > 320) w = 320 - x;
  if (y + h > 222) h = 222 - y;
  if (w <= 0 || h <= 0) return;
  eadk_display_push_rect_uniform((eadk_rect_t){(uint16_t)x, (uint16_t)(y + OY), (uint16_t)w, (uint16_t)h},
                                 (eadk_color_t)((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x1F)));
}
static eadk_color_t c565(rgb c) { return (eadk_color_t)((c >> 8 & 0xF800) | (c >> 5 & 0x07E0) | (c >> 3 & 0x1F)); }
static void DS(const char *s, int x, int y, rgb f, rgb b) {
  eadk_display_draw_string(s, (eadk_point_t){(uint16_t)x, (uint16_t)(y + OY)}, true, c565(f), c565(b));
}

/* int(a + (b - a) * n / d + .5), exactly */
static int mixc(int a, int b, int n, int d) { return (2 * a * d + 2 * (b - a) * n + d) / (2 * d); }
static rgb mixq(rgb a, rgb b, int n, int d) {
  rgb o = 0;
  for (int s = 16; s >= 0; s -= 8) o = o << 8 | (rgb)mixc((int)(a >> s & 255), (int)(b >> s & 255), n, d);
  return o;
}
/* mix(v, PNL, DZ * l / 4), with the Python's rounding */
static rgb dimq(rgb v, int l) {
  rgb o = 0;
  for (int s = 16; s >= 0; s -= 8) {
    int a = (int)(v >> s & 255), b = (int)(PNL >> s & 255), r = mixc(a, b, DZ * l, 400);
    for (int i = 0; i < NFIX * 5; i += 5)
      if (DIM_FIX[i] == DZ && DIM_FIX[i + 1] == l && DIM_FIX[i + 2] == a && DIM_FIX[i + 3] == b) r = DIM_FIX[i + 4];
    o = o << 8 | (rgb)r;
  }
  return o;
}
static rgb pc(const uint8_t *p, int k) { return (rgb)p[3 * k] << 16 | (rgb)p[3 * k + 1] << 8 | p[3 * k + 2]; }

/* the run lengths of a glyph or picture at X, Y; a: draw colour 0 too */
static void R(int X, int Y, const uint8_t *s, int w, int h, const rgb *P, int a, int b) {
  int x = 0, y = 0;
  while (y < h) {
    int o = *s++, c = o / b, n = o % b + 1;
    if (c || a) F(X + x, Y + y, n, 1, P[c]);
    x += n;
    if (x >= w) x = 0, y++;
  }
}
enum { FB, FG, FL };
static const glyph_t *gl(int f, char ch) {
  return f == FB ? &GB[ch - '0'] : f == FG ? &GG[ch == '+' ? 10 : ch - '0'] : &GL[ch - '1'];
}
/* text width */
static int tw(const char *s, int f) {
  int p = -4 * gl(f, s[0])->xo;
  for (; s[1]; s++) p += gl(f, s[0])->adv;
  const glyph_t *g = gl(f, s[0]);
  return (p + 4 * (g->xo + g->w) + 2) / 4;
}
/* text at X, Y in the palette P (ink f over g); b1: its background from row b0 to b1 too */
static void gt(const char *s, int f, int X, int Y, int P, rgb g, int b0, int b1) {
  int p = -4 * gl(f, s[0])->xo, q = X;
  for (; *s; s++) {
    const glyph_t *c = gl(f, *s);
    int x = (4 * X + p + 4 * c->xo + 2) / 4, y = Y + c->yo;
    p += c->adv;
    if (b1) {
      if (x > q) F(q, b0, x - q, b1 - b0, g);
      F(x, b0, c->w, y - b0, g);
      F(x, y + c->h, c->w, b1 - y - c->h, g);
    }
    R(x, y, RLE + c->off, c->w, c->h, TPAL + 8 * P, b1, 11);
    q = x + c->w;
  }
}

/* ------------------------------------------------------------------ the board */
static uint64_t occ(void) {
  uint64_t m = 0;
  for (int k = 0; k < 64; k++) m |= (uint64_t)(B[k] != 0) << k;
  return m;
}
static int SW(int s) { return SH_WH[s] & 15; }
static int SHh(int s) { return SH_WH[s] >> 4; }
static bool fits(uint64_t b, int s, int x, int y) { return !(b & SH_MASK[s] << (y * 8 + x)); }
static int anyfit(uint64_t b, int s) { /* the first place, y * 8 + x, or -1 */
  for (int y = 0; y < 9 - SHh(s); y++)
    for (int x = 0; x < 9 - SW(s); x++)
      if (fits(b, s, x, y)) return y * 8 + x;
  return -1;
}
/* the full rows and columns of b: how many, and their cells */
static int fl(uint64_t b, uint64_t *cells) {
  int n = 0;
  uint64_t s = 0;
  for (int i = 0; i < 8; i++) {
    uint64_t r = 0xFFull << 8 * i, c = 0x0101010101010101ull << i;
    if ((b & r) == r) n++, s |= r;
    if ((b & c) == c) n++, s |= c;
  }
  *cells = s;
  return n;
}
/* three pieces, if it can be done that all three fit, one after the other (in some order) */
static void newset(void) {
  static const char ORD[] = "012021102120201210";
  uint64_t B0 = occ();
  int s[3], e[3], have = 0;
  for (int t = 0; t < 18; t++) {
    for (int i = 0; i < 3; i++) {
      int r = (int)(rnd() % TW), j = 0;
      while (r >= WT[j]) r -= WT[j++];
      s[i] = j;
    }
    int ok = 0;
    for (int q = 0; q < 18 && !ok; q += 3) {
      uint64_t b = B0, L;
      ok = 1;
      for (int i = 0; i < 3; i++) {
        int S = s[ORD[q + i] - '0'], p = anyfit(b, S);
        if (p < 0) {
          ok = 0;
          break;
        }
        b |= SH_MASK[S] << p;
        fl(b, &L);
        b &= ~L;
      }
    }
    if (ok || (!have && (anyfit(B0, s[0]) >= 0 || anyfit(B0, s[1]) >= 0 || anyfit(B0, s[2]) >= 0))) {
      have = 1;
      for (int i = 0; i < 3; i++) e[i] = s[i];
    }
    if (ok) break;
  }
  if (!have)
    for (int i = 0; i < 3; i++) e[i] = s[i];
  int c[7] = {0, 1, 2, 3, 4, 5, 6}, n = 7;
  for (int i = 0; i < 3; i++) {
    int j = (int)(rnd() % (uint32_t)n);
    PS[i] = (int8_t)e[i], PCOL[i] = (uint8_t)c[j];
    for (n--; j < n; j++) c[j] = c[j + 1];
  }
}

/* ------------------------------------------------------------------ cells */
static uint8_t GP[45];
static int GPc = -1;
static const uint8_t *dp(int c, int r) {
  if (c < 0 || r < 0 || c > 7 || r > 7) return 0;
  int k = r * 8 + c;
  if (HL >> k & 1) return PA + 45 * (7 + (c + r + ph) % 3);
  if ((GH >> k & 1) && V) {
    int col = PCOL[sel];
    if (GPc != col) {
      GPc = col;
      for (int i = 0; i < 45; i++) GP[i] = (uint8_t)mixc((int)(EMP >> (16 - 8 * (i % 3)) & 255), PA[45 * col + i], 1, 2);
    }
    return GP;
  }
  return B[k] ? PA + 45 * (B[k] - 1) : 0;
}
static rgb gm(const uint8_t *p, int i, const uint8_t *q, int j) {
  return mixq(GAP, mixq(p ? pc(p, i) : GAP, q ? pc(q, j) : GAP, 1, 2), 1, 2);
}
/* how much of cell k is dimmed, in quarters */
static int pd(int k) {
  if (!DR[2]) return 0;
  int X = 7 + 20 * (k % 8), Y = 28 + 20 * (k / 8);
  int a = imin(X + 20, DR[0] + DR[2]) - imax(X, DR[0]), b = imin(Y + 20, DR[1] + DR[3]) - imax(Y, DR[1]);
  return a > 0 && b > 0 ? (a * b + 50) / 100 : 0;
}
static void ce(int k, bool f) {
  if ((FR >> k & 1) && !f) return;
  int c = k % 8, r = k / 8, l = pd(k), X = 8 + 20 * c, Y = 29 + 20 * r;
  const uint8_t *p = dp(c, r);
  rgb a = gm(dp(c - 1, r), 14, p, 10), b = gm(p, 14, dp(c + 1, r), 10), d = gm(dp(c, r - 1), 9, p, 0),
      e = gm(p, 9, dp(c, r + 1), 0), o = mixq(GAP, mixq(a, d, 1, 2), 1, 5);
  uint8_t q[45];
  if (l) {
    a = dimq(a, l), b = dimq(b, l), d = dimq(d, l), e = dimq(e, l), o = dimq(o, l);
    if (p) {
      for (int i = 0; i < 45; i++) q[i] = (uint8_t)mixc(p[i], (int)(PNL >> (16 - 8 * (i % 3)) & 255), DZ * l, 400);
      p = q;
    }
  }
  if (p)
    for (const uint8_t *u = RU; u < RU + 75; u += 5) F(X + u[0], Y + u[1], u[2], u[3], pc(p, u[4]));
  else F(X, Y, 19, 19, l ? dimq(EMP, l) : EMP);
  if ((GH >> k & 1) && !V) {
    rgb z = 0xFF5460;
    F(X, Y, 19, 2, z), F(X, Y + 17, 19, 2, z), F(X, Y + 2, 2, 15, z), F(X + 17, Y + 2, 2, 15, z);
  }
  F(X - 1, Y, 1, 19, a), F(X + 19, Y, 1, 19, b), F(X, Y - 1, 19, 1, d), F(X, Y + 19, 19, 1, e);
  F(X - 1, Y - 1, 1, 1, o), F(X + 19, Y - 1, 1, 1, o), F(X - 1, Y + 19, 1, 1, o), F(X + 19, Y + 19, 1, 1, o);
}
static void cells(uint64_t m) { /* in the order the Python's sets go */
  for (; m; m &= m - 1) ce(ctz(m), false);
}
static void cells_down(uint64_t m) { /* the Python's RQ.pop(): the last first */
  for (; m; m &= ~(1ull << (63 - __builtin_clzll(m)))) ce(63 - __builtin_clzll(m), false);
}
/* the cells a rectangle touches */
static uint64_t cs(const int *R4) {
  uint64_t s = 0;
  for (int k = 0; k < 64; k++) {
    int x = 7 + 20 * (k % 8), y = 28 + 20 * (k / 8);
    if (x < R4[0] + R4[2] && x + 21 > R4[0] && y < R4[1] + R4[3] && y + 21 > R4[1]) s |= 1ull << k;
  }
  return s;
}

/* ------------------------------------------------------------------ the right side */
static const int SX[3] = {200, 245, 291};
static void so(int s) {
  int x = SX[s];
  F(x - 22, 118, 45, 66, BG), F(x - 6, 184, 13, 12, BG);
  if (PS[s] >= 0) {
    int h = PS[s], w = SW(h), X = x - (w * 9 + 1) / 2, H = SHh(h), Y = imin(166 - H * 9 / 2, 182 - H * 9);
    uint64_t m = SH_MASK[h];
    const uint32_t *q = SLOT + 6 * (7 * (s == sel) + PCOL[s]);
    if (s != sel)
      for (int d = 2; d >= 1; d--)
        for (uint64_t c = m; c; c &= c - 1) {
          int v = ctz(c);
          F(X + 9 * (v % 8) + d, Y + 9 * (v / 8) + d, 9, 9, d == 2 ? 0x2C4A89 : 0x223E80);
        }
    for (uint64_t c = m; c; c &= c - 1) {
      int v = ctz(c), a = X + 9 * (v % 8), b = Y + 9 * (v / 8);
      F(a, b, 9, 9, q[0]), F(a, b + 2, 8, 3, q[1]), F(a, b, 8, 1, q[2]), F(a, b + 1, 8, 1, q[3]);
      F(a, b + 8, 9, 1, q[4]), F(a + 8, b, 1, 9, q[5]);
    }
  }
  char n[2] = {(char)('1' + s), 0};
  gt(n, FL, x - tw(n, FL) / 2, 180, s == sel ? P_GOLD_BG : P_WH_BG, BG, 0, 0);
}
/* the score, counting up: at most m digits drawn; 1 if some are left */
static int st(int m) {
  char s[12];
  int n = str(s, sw), x = 247 - n * 21 / 2;
  if (SDn != n) {
    F(172, 80, x - 172, 30, BG), F(x + n * 21, 80, 320 - x - n * 21, 30, BG);
    SDn = n, m = 99;
    for (int j = 0; j < 12; j++) SD[j] = 0;
  }
  for (int j = 0; j < n; j++)
    if (SD[j] != s[j]) {
      if (!m) return 1;
      const glyph_t *g = gl(FB, s[j]);
      int X = x + j * 21, a = (8 * X + 84 - g->adv + 8 * g->xo + 4) / 8, b = 75 + g->yo;
      F(X, 80, a - X, 30, BG), F(a + g->w, 80, X + 21 - a - g->w, 30, BG);
      F(a, 80, g->w, b - 80, BG), F(a, b + g->h, g->w, 110 - b - g->h, BG);
      R(a, b, RLE + g->off, g->w, g->h, TPAL + 8 * P_WH_BG, 1, 11);
      SD[j] = s[j], m--;
    }
  return 0;
}
/* the best, with its crown */
static void bt(void) {
  char s[12];
  str(s, be);
  int x = 315 - tw(s, FG);
  if (x != bx) {
    F(172, 24, 148, 20, BG);
    R(x - 22, 27, RLE + CR_RLE, 20, 14, CR_PAL, 0, 10);
    bx = x;
  }
  gt(s, FG, x, 27, P_BEST, BG, 28, 42);
}
static void scr(void) {
  bx = 0, SDn = 0;
  eadk_display_push_rect_uniform((eadk_rect_t){0, 0, 320, 240}, c565(BG));
  F(5, 26, 164, 164, 0x2B4A86), F(6, 27, 162, 162, 0x1F3460), F(7, 28, 161, 161, GAP);
  F(5, 26, 1, 1, BG), F(5, 189, 1, 1, BG), F(168, 26, 1, 1, BG), F(168, 189, 1, 1, BG);
  for (int k = 0; k < 64; k++) ce(k, false);
  for (int s = 0; s < 3; s++) so(s);
  st(99), bt();
}

/* ------------------------------------------------------------------ playing */
/* the ghost of the chosen piece, and the lines it would clear */
static void pv(void) {
  uint64_t o = GH | HL;
  GH = HL = 0, V = 0;
  if (sel >= 0) {
    int s = PS[sel];
    GH = SH_MASK[s] << (gy * 8 + gx), V = fits(occ(), s, gx, gy);
    if (V) fl(occ() | GH, &HL);
  }
  cells(o | GH | HL);
}
/* the points won (and the combo) over the board, for a while */
static void pu(uint32_t g) {
  char G[12], n[12];
  G[0] = '+', str(G + 1, g);
  int u = tw(G, FG), v = u, r = 3, h = 2, w = 0;
  if (cm > 1) str(n, (uint32_t)cm), w = 74 + tw(n, FB), v = imax(w, u), r = 2, h = 3;
  int c = imin(8, (v + 55) / 40 * 2), X = 88 - 10 * c, Y = 29 + 20 * r, W = 20 * c - 1, H = 20 * h - 1;
  int y = Y - 10 + (H - 40 - (H < 40)) / 2, x = 87 - u / 2; /* (a floor division) */
  uint64_t o = pq ? cs(DR) : 0;
  DR[0] = X - 10, DR[1] = Y - 10, DR[2] = W + 20, DR[3] = H + 20, pq = true, DZ = 82, FR = 0;
  for (int k = r; k < r + h; k++)
    for (int i = 4 - c / 2; i < 4 + c / 2; i++) FR |= 1ull << (k * 8 + i);
  uint64_t RQ = (o | cs(DR)) & ~FR;
  F(X, Y, W, H, 0x2E4070), F(X + 1, Y + 1, W - 2, H - 2, PNL);
  if (cm > 1) {
    R(87 - w / 2, y + 13, RLE + CB_RLE, 68, 15, CB_PAL, 0, 10);
    gt(n, FB, 87 - w / 2 + 74, y + 1, P_WH_PNL, PNL, 0, 0);
    gt(G, FG, x, y + 37, P_GOLD_PNL, PNL, 0, 0);
  } else gt(G, FG, x, Y + (H - 10) / 2 - 3, P_GOLD_PNL, PNL, 0, 0);
  cells_down(RQ);
  po = now + 750;
  if (!po) po = 1;
}
static void up(void) {
  if (pq) {
    uint64_t s = cs(DR);
    DR[2] = 0, FR = 0;
    cells_down(s);
  }
  po = 0, pq = false;
}
static void pk(int i) {
  int o = sel;
  sel = i;
  if (o >= 0) so(o);
  so(i);
  int s = PS[i], a = gx = imin(gx, 8 - SW(s)), b = gy = imin(gy, 8 - SHh(s)), d = 99;
  uint64_t m = occ();
  for (int y = 0; y < 9 - SHh(s); y++)
    for (int x = 0; x < 9 - SW(s); x++) {
      int e = (x - a) * (x - a) + (y - b) * (y - b);
      if (e < d && fits(m, s, x, y)) d = e, gx = x, gy = y;
    }
  pv();
}
static void au(void) {
  for (int i = 0; i < 3; i++)
    if (PS[i] >= 0 && anyfit(occ(), PS[i]) >= 0) {
      pk(i);
      return;
    }
}
static void pl(void) {
  int s = PS[sel], o = gy * 8 + gx;
  uint64_t m = SH_MASK[s] << o, c = HL, L;
  for (uint64_t t = m; t; t &= t - 1) B[ctz(t)] = (uint8_t)(PCOL[sel] + 1);
  GH = HL = 0;
  int n = fl(occ(), &L);
  uint32_t g = (uint32_t)__builtin_popcountll(m);
  cells(m);
  if (n) {
    for (uint64_t t = c; t; t &= t - 1) {
      int k = ctz(t);
      F(8 + 20 * (k % 8), 29 + 20 * (k / 8), 19, 19, 0xF4F8FF);
    }
    if (ANs >= 0) cells(AN);
    for (uint64_t t = L; t; t &= t - 1) B[ctz(t)] = 0;
    AN = c, ANs = 0, ANt = now + 20, cm++, sn = 0;
    g += 80 * (uint32_t)n + (cm > 1 ? 50 * (uint32_t)cm : 0);
  } else if (++sn > 2) cm = 0;
  sc += g;
  if (sc > be) be = sc, bt();
  int t = sel;
  PS[t] = -1, sel = -1;
  so(t);
  if (n) pu(g);
}

/* ------------------------------------------------------------------ keys, time, sleep */
#ifndef BB_FRAME /* (the tests count frames, and games over) */
#define BB_FRAME() ((void)0)
#define BB_GAMEOVER() ((void)0)
#endif
#define KB(k) (1ull << (k))
static uint64_t inject; /* a key the event loop saw pressed */
static bool held;       /* a key really held at the last look */
static uint64_t keys(void) {
  uint64_t s = eadk_keyboard_scan(), k = s | inject;
  inject = 0, held = s != 0;
  now = (uint32_t)eadk_timing_millis();
  return k;
}
/* until `next` (NONE: no hurry): sleeping in the event loop while no key is held, else a short nap */
static void nap(uint32_t next) {
  now = (uint32_t)eadk_timing_millis();
  if (held) {
    int32_t d = next == NONE ? FRAME : (int32_t)(next - now);
    eadk_timing_msleep((uint32_t)(d < 1 ? 1 : d > FRAME ? FRAME : d));
    BB_FRAME();
    return;
  }
  for (;;) {
    int32_t to = next == NONE ? 0x7FFFFFFF : (int32_t)(next - now);
    if (to < 1) to = 1;
    eadk_event_t e = eadk_event_get(&to);
    BB_FRAME();
    now = (uint32_t)eadk_timing_millis();
    if (e < 216) { /* a key (with Shift or Alpha or not) */
      inject = KB(e % 54);
      return;
    }
    if (next != NONE && (int32_t)(now - next) >= 0) return;
  }
}
static void save(void) {
  if (be == saved_be) return;
  uint8_t v[8] = {'B', 'B', 1, 0, (uint8_t)be, (uint8_t)(be >> 8), (uint8_t)(be >> 16), (uint8_t)(be >> 24)};
  if (ef_write(SAVE_NAME, v, sizeof v)) saved_be = be;
}

/* the moves: the arrows, and around ln: Shift Alpha x,n,t / e^x log / sin cos tan for the eight ways */
static const int8_t MV[12][3] = {{12, -1, -1}, {13, 0, -1}, {14, 1, -1}, {18, -1, 0}, {20, 1, 0}, {24, -1, 1},
                                 {25, 0, 1},   {26, 1, 1},  {1, 0, -1},  {2, 0, 1},  {0, -1, 0}, {3, 1, 0}};
/* 1 2 3: a piece; OK, EXE: place it; Backspace: put it back */
static const uint8_t AC[6] = {42, 43, 44, 4, 52, 17};
#define QUIT (KB(eadk_key_home) | KB(eadk_key_on_off) | KB(eadk_key_back))

static uint32_t next;
static void soon(uint32_t v) {
  if (next == NONE || (int32_t)(v - next) < 0) next = v;
}

/* a game, until the board is full (true) or the player leaves (false) */
static bool play(void) {
  for (int k = 0; k < 64; k++) B[k] = 0;
  sel = -1, sc = sw = 0, cm = sn = 0, po = 0, sl = 0, GH = HL = 0, pq = false, DR[2] = 0, FR = 0, ANs = -1;
  gx = gy = 3;
  newset();
  scr();
  au();
  uint32_t hd[12] = {0}, pr = 0;
  uint16_t hold = 0;
  tp = now;
  for (;;) {
    uint64_t K = keys();
    if (K & QUIT) return false;
    uint32_t t = now;
    int dx = 0, dy = 0;
    for (int i = 0; i < 12; i++)
      if (K >> MV[i][0] & 1) {
        if ((hold >> i & 1) && (int32_t)(t - hd[i]) < 0) continue;
        hd[i] = t + ((hold >> i & 1) ? 42 : 130), hold |= (uint16_t)(1 << i);
        dx += MV[i][1], dy += MV[i][2];
      } else hold &= (uint16_t)~(1 << i);
    uint32_t c = 0;
    for (int i = 0; i < 6; i++)
      if (K >> AC[i] & 1) c |= 1u << i;
    uint32_t h = c & ~pr;
    pr = c;
    if (po && (int32_t)(t - po) > 0) up();
    for (int i = 0; i < 3; i++)
      if ((h >> i & 1) && PS[i] >= 0 && sel != i) pk(i);
    if ((h & 32) && sel >= 0) {
      int o = sel;
      sel = -1;
      pv();
      so(o);
    }
    if (sel >= 0 && (dx || dy)) {
      int s = PS[sel], x = imin(imax(gx + dx, 0), 8 - SW(s)), y = imin(imax(gy + dy, 0), 8 - SHh(s));
      if (x != gx || y != gy) gx = x, gy = y, pv();
    }
    if (sel >= 0 && (h & 24) && V) {
      pl();
      if (PS[0] < 0 && PS[1] < 0 && PS[2] < 0) {
        newset();
        for (int s = 0; s < 3; s++) so(s);
      }
      bool any = false;
      for (int i = 0; i < 3; i++) any |= PS[i] >= 0 && anyfit(occ(), PS[i]) >= 0;
      if (!any) return true;
      au();
    }
    if (ANs >= 0 && (int32_t)(t - ANt) >= 0) {
      if (ANs < 2) {
        int z = ANs ? 7 : 13, o = (19 - z) / 2;
        for (uint64_t m = AN; m; m &= m - 1) {
          int k = ctz(m);
          if ((FR >> k & 1) || pd(k)) continue;
          int X = 8 + 20 * (k % 8), Y = 29 + 20 * (k / 8);
          F(X, Y, 19, 19, EMP), F(X + o, Y + o, z, z, 0xECF2FF);
        }
        ANs++, ANt = t + FRAME;
      } else {
        cells(AN);
        ANs = -1;
      }
    }
    if (HL && t - tp > 55) {
      tp = t, ph = (ph + 1) % 3;
      for (uint64_t m = HL; m; m &= m - 1)
        if (!pd(ctz(m))) ce(ctz(m), false);
    }
    if (sl) sl = st(1);
    else if (sw < sc) sw += (sc - sw) / 2 > 1 ? (sc - sw) / 2 : 1, sl = st(1);
    /* then sleep until what comes next */
    next = NONE;
    for (int i = 0; i < 12; i++)
      if (hold >> i & 1) soon(hd[i]);
    if (po) soon(po + 1);
    if (ANs >= 0) soon(ANt);
    if (HL) soon(tp + 56);
    if (sl || sw < sc) soon(t + FRAME);
    nap(next);
  }
}

int main(void) {
  np_app_begin();
  now = (uint32_t)eadk_timing_millis();
  seed ^= eadk_random() ^ now;
  if (!seed) seed = 1;
  uint32_t n = 0;
  const uint8_t *d = ef_read(SAVE_NAME, &n);
  if (d && n == 8 && d[0] == 'B' && d[1] == 'B' && d[2] == 1)
    be = saved_be = d[4] | d[5] << 8 | d[6] << 16 | (uint32_t)d[7] << 24;
  /* (the launcher's OK, still held, is no move) */
  for (int i = 0; i < 100 && (keys() & (KB(eadk_key_ok) | KB(eadk_key_exe))); i++) nap(NONE);
  while (play()) {
    /* no room left: the score, and OK to play again */
    BB_GAMEOVER();
    save();
    sw = sc;
    st(99);
    AN = 0, ANs = -1, FR = 0, po = 0, pq = false;
    DR[0] = 6, DR[1] = 66, DR[2] = 164, DR[3] = 88, DZ = 90;
    for (int k = 0; k < 64; k++) ce(k, false);
    char s[20] = "Score ";
    int l = 6 + str(s + 6, sc);
    DS("PLUS DE PLACE", 22, 80, WH, PNL);
    DS(s, 87 - 5 * l, 102, GOLD, PNL);
    DS("OK: rejouer", 32, 124, 0xC8D7FF, PNL);
    bool quit = false;
    for (int w = 1, i = 0; i < 3 && !quit; i++, w = !w) /* let go, press, let go */
      for (;;) {
        uint64_t k = keys();
        if (k & QUIT) {
          quit = true;
          break;
        }
        if (((k & (KB(eadk_key_ok) | KB(eadk_key_exe))) != 0) != w) break;
        nap(NONE);
      }
    if (quit) break;
    DR[2] = 0;
  }
  save();
  return np_app_end();
}
