/* PolyTrack on a computer, for tests and pictures (make host, make test).
 *
 *   play test DIR            the data read back (tools/shrink.py) and the physics gathered as the game did; the far
 *                            pictures against the parts (PICS=folder: some saved), every row of the race drawn; every
 *                            track driven to the finish by its recorded run, to the same frame and
 *                            hash on every computer; the checkpoints in order, respawns, restarts; the whole app
 *                            through its keys, every track one after the other; saves written and read back,
 *                            damaged saves, a full storage, the ghosts; 300 sessions of random keys
 *   play shots DIR [MS]      pictures of the screens, the race MS ms into Summer 1's run (DIR/<name>.ppm)
 *   play view DIR T MS [Q]   a picture of track T after MS ms of its recorded run, at quality Q (DIR/view.ppm)
 *   play film DIR T MS STEP  MS ms of track T's recorded run, a frame every STEP ms (DIR/<frame>_<ms>.raw, for
 *                            tools/record.py --frames)
 *   play probe DIR T MS [K]  the car's state after MS ms of the run, then a second of keys K (IN_ bits)
 *   play cam DIR T X Y Z TX TY TZ   track T seen from (X, Y, Z) looking at (TX, TY, TZ) (DIR/cam.ppm)
 * A run found by tests/route.c can be looked at before it goes into routes.h: ROUTE_FILE=its output. */
#define main pt_app_main
#include "../src/main.c"
#undef main
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "routes.h"
#include "../../../launcher/src/gfx.h"

/* ---------------------------------------------------------------- the calculator, on a computer */
static uint16_t fb[240][320];
void plat_push(int x, int y, int w, int h, const uint16_t *px) {
  for (int j = 0; j < h; j++)
    if (y + j < 240)
      for (int i = 0; i < w; i++) fb[y + j][x + i] = px[j * w + i];
}
void *np_alloc(uint32_t n) { (void)n; return 0; }
static uint32_t clock_ms, tick = 5, nap = 1;   /* ms a look at the keys takes; a sleep's share of what it asks */
static uint32_t (*script)(uint32_t n);
static uint32_t calls, quit_at;
uint32_t plat_keys(void) {
  clock_ms += tick;
  calls++;
  if (quit_at && calls >= quit_at) return PK_HOME;
  return script ? script(calls) : 0;
}
uint32_t plat_millis(void) { return clock_ms; }
void plat_sleep(uint32_t ms) { clock_ms += ms * nap; }
void plat_vblank(void) {}
bool plat_slow(void) { return false; }
void plat_begin(void) {}
int plat_end(void) { return 0; }

#define NFILES 6
static struct { char name[32]; uint8_t data[16384]; uint32_t len; bool on; } files[NFILES];
static bool storage_full;
static int writes;
bool plat_save(const char *name, const void *data, uint32_t len) {
  if (storage_full) return false;
  int k = -1;
  for (int i = 0; i < NFILES; i++)
    if (files[i].on && !strcmp(files[i].name, name)) k = i;
  for (int i = 0; i < NFILES && k < 0; i++)
    if (!files[i].on) k = i;
  if (k < 0 || len > sizeof files[k].data) return false;
  strcpy(files[k].name, name), memcpy(files[k].data, data, len), files[k].len = len, files[k].on = true;
  writes++;
  return true;
}
const uint8_t *plat_load(const char *name, uint32_t *len) {
  for (int i = 0; i < NFILES; i++)
    if (files[i].on && !strcmp(files[i].name, name)) return *len = files[i].len, files[i].data;
  return 0;
}
static uint8_t *file_data(const char *name, uint32_t *len) {
  for (int i = 0; i < NFILES; i++)
    if (files[i].on && !strcmp(files[i].name, name)) return *len = files[i].len, files[i].data;
  return 0;
}
static void forget(const char *name) {
  for (int i = 0; i < NFILES; i++)
    if (files[i].on && !strcmp(files[i].name, name)) files[i].on = false;
}
static void forget_all(void) {
  for (int i = 0; i < NFILES; i++) files[i].on = false;
}

static void shot(const char *dir, const char *name) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s.ppm", dir, name);
  FILE *f = fopen(path, "wb");
  if (!f) exit(2);
  fprintf(f, "P6 320 240 255\n");
  for (int y = 0; y < 240; y++)
    for (int x = 0; x < 320; x++) {
      uint16_t c = fb[y][x];
      fputc((c >> 11) * 255 / 31, f), fputc((c >> 5 & 63) * 255 / 63, f), fputc((c & 31) * 255 / 31, f);
    }
  fclose(f);
}

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---------------------------------------------------------------- the recorded runs (routes.h) */
static uint8_t slots[60000];        /* the keys, 10 ms each */
static int nslots;
static void route_decode(const char *s) {
  nslots = 0;
  while (*s && nslots < (int)sizeof slots) {
    char c = *s++;
    uint8_t k;
    if (c >= 'a' && c <= 'p') k = (uint8_t)(c - 'a');
    else if (c >= 'A' && c <= 'P') k = (uint8_t)(c - 'A' + IN_RESET);
    else continue;
    int r = 0;
    while (*s >= '0' && *s <= '9') r = r * 10 + (*s++ - '0');
    if (!r) r = 1;
    while (r-- && nslots < (int)sizeof slots) slots[nslots++] = k;
  }
}
static char file_route[400000];
static void route_load(int t) {
  const char *path = getenv("ROUTE_FILE");
  FILE *f = path ? fopen(path, "r") : NULL;
  if (!f) {
    route_decode(pt_routes[t]);
    return;
  }
  /* (the letters between quotes) */
  int n = 0, ch, in = 0;
  while ((ch = fgetc(f)) != EOF && n < (int)sizeof file_route - 1) {
    if (ch == '"') in = !in;
    else if (in) file_route[n++] = (char)ch;
  }
  file_route[n] = 0;
  fclose(f);
  route_decode(file_route);
}
static unsigned route_keys(uint32_t frame) { return frame / 10 < (uint32_t)nslots ? slots[frame / 10] : 0; }

static car_t c1;                    /* (the tests' car) */
static void render_race(const car_t *c, chase_t *ch, float dt) {
  look = car_look_of(c);
  look.paint = sv.p.paint;
  chase_update(ch, &cam, dt, look.pos, look.rot, c->speed);
  ui.screen = V_RACE, ui.started = 1;
  pt_render(&sv, c, &cam, &look, NULL, &ui);
}

/* ---------------------------------------------------------------- the data (tools/shrink.py) */
static pt_inst data_in[4096];
static int data_i[4096], data_n;
static void data_inst(int i, const pt_inst *in, void *ctx) {
  (void)ctx;
  if (data_n < 4096) data_in[data_n] = *in, data_i[data_n++] = i;
}
/* every bit field read back: each part's vertices, physics triangles and pieces, each track's parts placed */
static void test_data(void) {
  int bad = 0;
  uint32_t end = 0;                 /* (the furthest bit read, in bytes) */
  for (int i = 0; i < PT_NPARTS; i++) {
    const pt_part *p = &pt_parts[i];
    bool ok = p->ncol <= PT_MAX_NCOL && p->gx * p->gz < 255 && p->chunk + p->nchunk <= (int)(sizeof pt_chunks / sizeof pt_chunks[0]);
    for (uint32_t k = 0; k < p->nv; k++) {
      int32_t v[3];
      pt_vertex(p, k, v);
      for (int a = 0; a < 3; a++) ok &= v[a] >= -32768 && v[a] < 32768;
    }
    pt_reader r = pt_col_reader(p);
    int next = 0;
    for (int t = 0; t < p->ncol; t++) {
      /* (each block's head: where it starts, and the cells of its triangles) */
      uint32_t hb = (uint32_t)(t / PT_BLK) * 48u;
      if (t % PT_BLK == 0) ok &= pt_bits(pt_blob + p->col, hb, 16) == r.bit && (int)pt_bits(pt_blob + p->col, hb + 16, 12) == next;
      for (int j = 0; j < 3; j++) {
        int k = pt_vnum(&r, &next, PT_KCOL);
        ok &= k >= 0 && k < p->nv;
        int32_t q[3];
        pt_vertex(p, (uint32_t)k, q);
        int cx = (int)floor((q[0] - p->lo[0]) / 1280.0), cz = (int)floor((q[2] - p->lo[2]) / 1280.0);
        cx = cx < 0 ? 0 : cx >= p->gx ? p->gx - 1 : cx, cz = cz < 0 ? 0 : cz >= p->gz ? p->gz - 1 : cz;
        ok &= cx >= (int)pt_bits(pt_blob + p->col, hb + 28, 5) && cx <= (int)pt_bits(pt_blob + p->col, hb + 33, 5);
        ok &= cz >= (int)pt_bits(pt_blob + p->col, hb + 38, 5) && cz <= (int)pt_bits(pt_blob + p->col, hb + 43, 5);
      }
    }
    if ((uint32_t)(r.p - pt_blob) + (r.bit + 7) / 8 > end) end = (uint32_t)(r.p - pt_blob) + (r.bit + 7) / 8;
    for (int c = 0; c < p->nchunk; c++) {
      const pt_chunk *ch = &pt_chunks[p->chunk + c];
      pt_reader q = {pt_blob + ch->off, 0};
      for (int k = 0; k < ch->nv; k++) ok &= (int)pt_get(&q, p->ib) < p->nv;
      int nx = 0;
      for (int t = 0; t < ch->ntri; t++) {
        for (int k = 0; k < 3; k++) {
          int v = pt_vnum(&q, &nx, PT_KREN);
          ok &= v >= 0 && v < ch->nv;
        }
        if (!pt_get(&q, 1)) ok &= pt_get(&q, 5) < PT_NMAT;
      }
      ok &= nx == ch->nv;           /* (each vertex of a piece used) */
      if (ch->off + (q.bit + 7) / 8 > end) end = ch->off + (q.bit + 7) / 8;
    }
    if (!ok) bad++, printf("part %d's data is wrong\n", i);
  }
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    const pt_track *tr = W.t;
    bool ok = tr->id < PT_NOFFICIAL && world_track_of(tr->id) == t;
    /* (each one alone, and as the whole track's are gone through) */
    data_n = 0;
    world_query(V3(-1e5f, -1e5f, -1e5f), V3(1e5f, 1e5f, 1e5f), data_inst, NULL);
    ok &= data_n == tr->ninst;
    for (int i = 0; i < data_n; i++) {
      pt_inst in;
      world_inst(data_i[i], &in);
      ok &= !memcmp(&in, &data_in[i], sizeof in) && in.part < PT_NPARTS && in.orient < 24;
      ok &= !pt_parts[in.part].simple || pt_masks[tr->mask + in.mask] != 0;
      ok &= data_i[i] == i;         /* (by cell, then by number) */
    }
    ok &= pt_tcells[tr->cell + tr->gw * tr->gh] == tr->ninst;
    if (!ok) bad++, printf("%s's parts placed are wrong\n", tr->name);
  }
  /* the far picture (render.c: far_piece): each track's pieces one after the other, each in one of its cells with parts
     in it, their vertices each new one in turn and within the piece's size, every triangle's colour in the track's
     list, as many bytes as the head says */
  for (int t = 0; t < PT_NTRACKS; t++) {
    const pt_track *tr = &pt_tracks[t];
    int nkeys = (t + 1 < PT_NTRACKS ? pt_tracks[t + 1].fkey : (int)(sizeof pt_farkey / sizeof pt_farkey[0])) - tr->fkey;
    const uint8_t *h = pt_blob + tr->far;
    bool ok = tr->nfar > 0 && nkeys > 0 && (1 << tr->fkb) >= nkeys;
    int ntris = 0;
    for (int i = 0; i < tr->nfar && ok; i++) {
      uint32_t len = pt_bits(h, 0, 12), ntri = pt_bits(h, 12, 10), nv = pt_bits(h, 22, 8) + 1, cell = pt_bits(h, 30, 8);
      int ext[3] = {(int)pt_bits(h, 80, 8) * PT_FAR_Q, (int)pt_bits(h, 88, 8) * PT_FAR_Q, (int)pt_bits(h, 96, 8) * PT_FAR_Q};
      ok &= cell < (uint32_t)(tr->gw * tr->gh) && pt_tcells[tr->cell + cell] < pt_tcells[tr->cell + cell + 1] && ntri > 0;
      static int16_t qv[256][3];
      pt_reader r = {h + 13, 0};
      int next = 0;
      for (uint32_t k = 0; k < ntri && ok; k++) {
        int iv[3];
        for (int j = 0; j < 3; j++) {
          if (!pt_get(&r, 1)) {
            iv[j] = pt_vback(&r, next, PT_KREN);
            ok &= iv[j] >= 0 && iv[j] < next;
            continue;
          }
          ok &= next < (int)nv;
          if (!ok) break;
          const int16_t *r0 = j ? qv[iv[0]] : next ? qv[next - 1] : NULL;
          const int16_t *r1 = j > 1 ? qv[iv[1]] : j == 1 && next ? qv[next - 1] : NULL;
          for (int a = 0; a < 3; a++) {
            int b0 = r0 ? r0[a] : 0;
            if (pt_get(&r, 1)) qv[next][a] = (int16_t)b0;
            else if (pt_get(&r, 1)) qv[next][a] = (int16_t)(r1 ? r1[a] : 0);
            else {
              int n = __builtin_ctz(pt_bits(r.p, r.bit, 16) | 0x10000u);
              r.bit += (uint32_t)n + 1;
              uint32_t m = (1u << n) | pt_get(&r, n), z = ((m - 1u) << PT_FAR_KV) | pt_get(&r, PT_FAR_KV);
              qv[next][a] = (int16_t)(b0 + ((z & 1) ? -(int)((z + 1) >> 1) : (int)(z >> 1)));
            }
            ok &= qv[next][a] >= 0 && qv[next][a] <= ext[a];
          }
          iv[j] = next++;
        }
        ok &= iv[0] != iv[1] && iv[1] != iv[2] && iv[0] != iv[2];
        if (!pt_get(&r, 1)) ok &= (int)pt_get(&r, tr->fkb) < nkeys;
      }
      ok &= next == (int)nv && 13 + (r.bit + 7) / 8 == len;
      ntris += (int)ntri;
      h += len;
    }
    uint32_t to = t + 1 < PT_NTRACKS ? pt_tracks[t + 1].far : PT_BLOB_SIZE - 5;
    ok &= (uint32_t)(h - pt_blob) == to;
    CHECK(ok, "%s's far picture is wrong", tr->name);
    printf("%-9s far picture: %d pieces, %d triangles\n", tr->name, tr->nfar, ntris);
  }
  CHECK(!bad, "%d parts or tracks with wrong data", bad);
  CHECK(end + 4 <= PT_BLOB_SIZE, "data.bin is read past its end (%u bytes)", end);
}

/* ---------------------------------------------------------------- the pictures */
static uint16_t pic[3][240][320];
static void draw_view(const camera_t *c, bool track, uint16_t (*out)[320]) {
  rd_begin(c, W.t->env, W.t->sun, false);
  if (track) rd_track();
  static color_t st[320 * 24];
  color_t *old = gfx_buf;
  gfx_buf = st;
  for (int y = 0; y < 240; y += 24) {
    gfx_y0 = y, gfx_y1 = y + 24;
    rd_draw();
    memcpy(out[y], st, sizeof st);
  }
  gfx_buf = old;
}
static camera_t view_cam(v3 p, v3 at) {
  camera_t c;
  c.pos = p, c.fwd = vnorm(vsub(at, p));
  c.right = vnorm(vcross(c.fwd, V3(0.0f, 1.0f, 0.0f)));
  c.up = vcross(c.right, c.fwd);
  c.fov = 70.0f;
  return c;
}
/* the far picture where the parts are: each cell of each track seen from two sides, drawn as its parts, then as its
   far picture: the same pixels covered (the far picture leaves out the faces thinner than 1.5 m: the barriers), of
   much the same colours there; and every row of the race drawn, at any quality */
static int count_twice(uint16_t (*p)[320]) {
  int n = 0;
  for (int y = 0; y < 240; y += 2) n += !memcmp(p[y], p[y + 1], sizeof p[y]);
  return n;
}
static void test_pictures(void) {
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    const pt_track *tr = W.t;
    W.mseg = 0;                     /* (no mountains: the track alone against the ground) */
    long both = 0, either = 0, close = 0;
    int cells = 0;
    rd_detail = RD_LEVELS - 1;
    for (int c = 0; c < tr->gw * tr->gh; c++) {
      if (pt_tcells[tr->cell + c] == pt_tcells[tr->cell + c + 1]) continue;
      v3 mid = V3((float)(tr->gx0 + c % tr->gw) * 40.0f + 20.0f, 0.0f, (float)(tr->gz0 + c / tr->gw) * 40.0f + 20.0f);
      pt_inst in;
      world_inst(pt_tcells[tr->cell + c], &in);
      mid.y = world_origin(&in).y;
      cells++;
      for (int v = 0; v < 2; v++) {
        v3 eye = vadd(mid, v ? V3(-45.0f, 30.0f, 35.0f) : V3(40.0f, 50.0f, -25.0f));
        camera_t cam = view_cam(eye, mid);
        rd_only_cell = c + 1;
        draw_view(&cam, false, pic[0]);
        rd_near_fix = 1e5f;         /* (as its parts) */
        draw_view(&cam, true, pic[1]);
        bool full = !rd_dropped;
        rd_near_fix = 1e-3f;        /* (as the far picture: the camera is in another cell) */
        draw_view(&cam, true, pic[2]);
        rd_near_fix = 0.0f, rd_only_cell = 0;
        CHECK(full && !rd_dropped, "%s, cell %d: room for all of it", tr->name, c);
        for (int y = 0; y < 240; y++)
          for (int x = 0; x < 320; x++) {
            bool a = pic[1][y][x] != pic[0][y][x], b = pic[2][y][x] != pic[0][y][x];
            both += a && b, either += a || b;
            if (a && b) {
              uint16_t p = pic[1][y][x], q = pic[2][y][x];
              int dr = abs((p >> 11) - (q >> 11)) * 2, dg = abs((p >> 5 & 63) - (q >> 5 & 63)), db = abs((p & 31) - (q & 31)) * 2;
              close += dr <= 8 && dg <= 8 && db <= 8;
            }
          }
        if (getenv("PICS") && c % 10 == 0) {
          /* (PICS=folder: some of the pictures saved, the parts then the far picture) */
          for (int k = 1; k < 3; k++) {
            memcpy(fb, pic[k], sizeof fb);
            char name[48];
            snprintf(name, sizeof name, "far_t%d_c%d_v%d_%s", t + 1, c, v, k == 1 ? "parts" : "far");
            shot(getenv("PICS"), name);
          }
        }
      }
    }
    double iou = either ? (double)both / (double)either : 0.0, same = both ? (double)close / (double)both : 0.0;
    printf("%-9s far picture against its parts (%d cells): %.1f %% of the pixels covered the same, %.1f %% of those "
           "of nearly the same colour\n", tr->name, cells, 100.0 * iou, 100.0 * same);
    CHECK(iou > 0.85 && same > 0.85, "%s's far picture is not where its parts are", tr->name);
    /* every row its own: the race at the lowest quality has no more rows drawn twice than at the highest (half the
       rows, as the game once drew them at its lowest qualities, would be 120) */
    world_load(t);
    route_load(t);
    car_reset(&c1);
    chase_t ch;
    camera_t c;
    chase_reset(&ch, c1.pos, c1.rot);
    for (uint32_t f = 0; f < 12000; f++) {
      car_step(&c1, route_keys(f));
      if (f % 33 == 0) chase_update(&ch, &c, 0.033f, c1.pos, c1.rot, c1.speed);
    }
    rd_detail = 0;
    draw_view(&c, true, pic[1]);
    rd_detail = RD_LEVELS - 1;
    draw_view(&c, true, pic[2]);
    int twice = count_twice(pic[1]), twice6 = count_twice(pic[2]);
    CHECK(twice <= twice6 + 4, "%s: %d pairs of rows drawn the same at the lowest quality (%d at the highest)",
          tr->name, twice, twice6);
  }
}

/* the physics' triangles near a point, gathered as the game did with its 5 m grids (each cell's triangles by
   number, each triangle once, at the first cell it's in): the same triangles in the same order as world_gather */
typedef struct { v3 lo, hi; wtri *out; int n; } ref_t;
static void ref_inst(int i, const pt_inst *in, void *ctx) {
  ref_t *g = ctx;
  const pt_part *p = &pt_parts[in->part];
  const int8_t *o = world_orient(in);
  v3 o0 = world_origin(in);
  uint32_t mask = p->simple ? pt_masks[W.t->mask + in->mask] : 0xFFFFFFFFu;
  /* every triangle of the part with its cells, then cell by cell */
  static int32_t v[PT_MAX_NCOL][3][3];
  pt_reader r = pt_col_reader(p);
  int next = 0;
  for (int t = 0; t < p->ncol; t++)
    for (int k = 0; k < 3; k++) pt_vertex(p, (uint32_t)pt_vnum(&r, &next, PT_KCOL), v[t][k]);
  static uint8_t seen[PT_MAX_NCOL];
  memset(seen, 0, sizeof seen);
  for (int cz = 0; cz < p->gz; cz++)
    for (int cx = 0; cx < p->gx; cx++) {
      /* (the cell must meet the query box, in the part's space) */
      v3 a = V3((float)p->lo[0] / PT_FIX + 5.0f * (float)cx, -1000.0f, (float)p->lo[2] / PT_FIX + 5.0f * (float)cz);
      v3 lw, hw;
      v3 ql = vsub(g->lo, o0), qh = vsub(g->hi, o0);
      v3 c0 = V3(o[0] * ql.x + o[3] * ql.y + o[6] * ql.z, o[1] * ql.x + o[4] * ql.y + o[7] * ql.z, o[2] * ql.x + o[5] * ql.y + o[8] * ql.z);
      v3 c1 = V3(o[0] * qh.x + o[3] * qh.y + o[6] * qh.z, o[1] * qh.x + o[4] * qh.y + o[7] * qh.z, o[2] * qh.x + o[5] * qh.y + o[8] * qh.z);
      lw = V3(pt_minf(c0.x, c1.x), 0, pt_minf(c0.z, c1.z)), hw = V3(pt_maxf(c0.x, c1.x), 0, pt_maxf(c0.z, c1.z));
      int gx0 = (int)floorf((lw.x - (float)p->lo[0] / PT_FIX) / 5.0f), gx1 = (int)floorf((hw.x - (float)p->lo[0] / PT_FIX) / 5.0f);
      int gz0 = (int)floorf((lw.z - (float)p->lo[2] / PT_FIX) / 5.0f), gz1 = (int)floorf((hw.z - (float)p->lo[2] / PT_FIX) / 5.0f);
      (void)a;
      if (cx < gx0 || cx > gx1 || cz < gz0 || cz > gz1) continue;
      for (int t = 0; t < p->ncol; t++) {
        /* (its cells, as tools/pack.py: its box 0.05 m wider, in metres) */
        double x0 = 1e9, x1 = -1e9, z0 = 1e9, z1 = -1e9;
        for (int k = 0; k < 3; k++) {
          x0 = fmin(x0, v[t][k][0] / 256.0), x1 = fmax(x1, v[t][k][0] / 256.0);
          z0 = fmin(z0, v[t][k][2] / 256.0), z1 = fmax(z1, v[t][k][2] / 256.0);
        }
        int a0 = (int)floor((x0 - p->lo[0] / 256.0 - 0.05) / 5), a1 = (int)floor((x1 - p->lo[0] / 256.0 + 0.05) / 5);
        int b0 = (int)floor((z0 - p->lo[2] / 256.0 - 0.05) / 5), b1 = (int)floor((z1 - p->lo[2] / 256.0 + 0.05) / 5);
        a0 = a0 < 0 ? 0 : a0 >= p->gx ? p->gx - 1 : a0, a1 = a1 < 0 ? 0 : a1 >= p->gx ? p->gx - 1 : a1;
        b0 = b0 < 0 ? 0 : b0 >= p->gz ? p->gz - 1 : b0, b1 = b1 < 0 ? 0 : b1 >= p->gz ? p->gz - 1 : b1;
        if (cx < a0 || cx > a1 || cz < b0 || cz > b1 || seen[t]) continue;
        seen[t] = 1;
        if (t < 32 && !(mask & (1u << t))) continue;
        v3 w[3];
        for (int k = 0; k < 3; k++) {
          v3 lp = V3((float)v[t][k][0] / PT_FIX, (float)v[t][k][1] / PT_FIX, (float)v[t][k][2] / PT_FIX);
          w[k] = vadd(V3(o[0] * lp.x + o[1] * lp.y + o[2] * lp.z, o[3] * lp.x + o[4] * lp.y + o[5] * lp.z,
                         o[6] * lp.x + o[7] * lp.y + o[8] * lp.z), o0);
        }
        float bx0 = pt_minf(w[0].x, pt_minf(w[1].x, w[2].x)), bx1 = pt_maxf(w[0].x, pt_maxf(w[1].x, w[2].x));
        float by0 = pt_minf(w[0].y, pt_minf(w[1].y, w[2].y)), by1 = pt_maxf(w[0].y, pt_maxf(w[1].y, w[2].y));
        float bz0 = pt_minf(w[0].z, pt_minf(w[1].z, w[2].z)), bz1 = pt_maxf(w[0].z, pt_maxf(w[1].z, w[2].z));
        if (bx0 > g->hi.x || bx1 < g->lo.x || by0 > g->hi.y || by1 < g->lo.y || bz0 > g->hi.z || bz1 < g->lo.z) continue;
        if (!(vlen(vcross(vsub(w[1], w[0]), vsub(w[2], w[0]))) > 1e-9f)) continue;
        if (g->n < PT_CACHE) g->out[g->n].a = w[0], g->out[g->n].b = w[1], g->out[g->n].c = w[2];
        g->n++;
      }
    }
  (void)i;
}
static void test_gather(void) {
  static wtri got[PT_CACHE], want[PT_CACHE * 4];
  int bad = 0, n = 0, most = 0;
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    route_load(t);
    car_reset(&c1);
    for (uint32_t f = 0; f < 600000 && !c1.finish; f++) {
      car_step(&c1, route_keys(f));
      if (f % 97) continue;
      /* round the car, and somewhere off it */
      for (int j = 0; j < 2; j++) {
        v3 c = j ? vadd(c1.pos, V3((float)(f % 13) - 6.0f, (float)(f % 7) - 3.0f, (float)(f % 11) - 5.0f)) : c1.pos;
        v3 h = V3(5.0f, 5.0f, 5.0f);
        int k = world_gather(vsub(c, h), vadd(c, h), got, PT_CACHE);
        ref_t r = {vsub(c, h), vadd(c, h), want, 0};
        world_query(r.lo, r.hi, ref_inst, &r);
        int m = 0;
        for (int q = 0; q < k && m < r.n; q++, m++)
          if (memcmp(&got[q].a, &want[m].a, sizeof(v3)) || memcmp(&got[q].b, &want[m].b, sizeof(v3)) ||
              memcmp(&got[q].c, &want[m].c, sizeof(v3)))
            break;
        /* (the mountains come after the track's) */
        if (m != (r.n < PT_CACHE ? r.n : PT_CACHE)) bad++;
        n++, most = r.n > most ? r.n : most;
      }
    }
  }
  CHECK(!bad, "%d of %d gathers not as the grid gave them", bad, n);
  printf("gathers: %d, as the grid gave them (up to %d triangles)\n", n, most);
}

/* ---------------------------------------------------------------- the tests */
/* the runs: to the finish, at the frame and with the hash recorded; the checkpoints in order on the way */
static void test_runs(void) {
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    route_load(t);
    car_reset(&c1);
    int n = car_checkpoints();
    uint16_t last = 0;
    bool order_ok = true;
    for (uint32_t f = 0; f < 600000 && !c1.finish; f++) {
      car_step(&c1, route_keys(f));
      if (c1.next_cp != last) {
        if (c1.next_cp != last + 1 || (last < 64 && c1.cp_frames[last] != c1.frames)) order_ok = false;
        last = c1.next_cp;
      }
    }
    uint32_t h = car_hash(&c1);
    printf("%-9s %s %6u ms, hash %08x\n", pt_tracks[t].name, c1.finish ? "finished in" : "NOT FINISHED", c1.finish, h);
    CHECK(c1.finish, "%s: not finished", pt_tracks[t].name);
    CHECK(c1.next_cp == n, "%s: finished with %d of %d checkpoints", pt_tracks[t].name, c1.next_cp, n);
    CHECK(order_ok, "%s: checkpoints out of order", pt_tracks[t].name);
    CHECK(nslots && (slots[0] & (IN_UP | IN_DOWN | IN_LEFT | IN_RIGHT)), "%s: the run doesn't start with a driving key",
          pt_tracks[t].name);
    CHECK(c1.finish == pt_route_ms[t], "%s: finished in %u ms, recorded %u", pt_tracks[t].name, c1.finish, pt_route_ms[t]);
    CHECK(h == pt_route_hash[t], "%s: hash %08x, recorded %08x (the physics isn't the same here)", pt_tracks[t].name, h,
          pt_route_hash[t]);
  }
}

/* puts the car at rest in a detector, and takes a frame */
static void put_in(car_t *c, int k) {
  detector_t d;
  world_detector(k, &d);
  c->pos = vmul(vadd(d.lo, d.hi), 0.5f);
  c->vel = c->ang = V3(0.0f, 0.0f, 0.0f);
  c->cache_ok = 0;
  car_step(c, 0);
}

/* the detector of the o-th checkpoint order (smallest first) */
static int det_of_order(int o) {
  const pt_track *tr = W.t;
  uint16_t got[64];
  int ng = 0;
  detector_t d;
  for (int j = 0; j < tr->ncp; j++) {
    world_detector(j, &d);
    bool dup = false;
    for (int m = 0; m < ng; m++) dup |= got[m] == d.order;
    if (!dup && ng < 64) got[ng++] = d.order;
  }
  for (int i = 0; i < tr->ncp; i++) {
    world_detector(i, &d);
    int below = 0;
    for (int m = 0; m < ng; m++) below += got[m] < d.order;
    if (below == o) return i;
  }
  return -1;
}

/* checkpoints count in their order only, the finish after all of them */
static void test_checkpoints(void) {
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    car_reset(&c1);
    const pt_track *tr = W.t;
    int n = car_checkpoints();
    put_in(&c1, tr->ncp);
    CHECK(!c1.finish && c1.next_cp == 0, "%s: the finish counted before the checkpoints", tr->name);
    if (n >= 2) {
      put_in(&c1, det_of_order(n - 1));
      CHECK(c1.next_cp == 0, "%s: the last checkpoint counted first", tr->name);
    }
    for (int o = 0; o < n; o++) {
      int k = det_of_order(o);
      CHECK(k >= 0, "%s: no checkpoint of order %d", tr->name, o);
      if (k < 0) break;
      put_in(&c1, k);
      CHECK(c1.next_cp == o + 1, "%s: checkpoint %d not taken", tr->name, o);
      CHECK(!c1.finish, "%s: finished early", tr->name);
    }
    put_in(&c1, tr->ncp);
    CHECK(c1.finish, "%s: the finish didn't count after every checkpoint", tr->name);
  }
}

/* respawns: back to the last flat checkpoint, standing, its count kept; a held key is one respawn; none before */
static void test_respawn(void) {
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    route_load(t);
    car_reset(&c1);
    car_step(&c1, IN_RESET | IN_UP);
    v3 s0;
    qt q0;
    world_start(&s0, &q0);
    CHECK(!c1.has_respawn && vlen(vsub(c1.pos, s0)) < 0.5f, "%s: a respawn before any checkpoint", pt_tracks[t].name);
    uint32_t f = 1;
    while (f < 600000 && !c1.has_respawn && !c1.finish) car_step(&c1, route_keys(f++));
    if (!c1.has_respawn) continue;  /* (only checkpoints on walls: none to go back to) */
    for (int i = 0; i < 1500 && !c1.finish; i++) car_step(&c1, route_keys(f++));
    if (c1.finish) continue;
    uint16_t cp = c1.next_cp;
    uint32_t frames = c1.frames;
    car_step(&c1, IN_RESET);
    CHECK(vlen(vsub(c1.pos, c1.respawn.pos)) < 0.05f, "%s: not back at the checkpoint", pt_tracks[t].name);
    CHECK(c1.next_cp == c1.respawn.next && c1.next_cp <= cp, "%s: the checkpoints' count changed", pt_tracks[t].name);
    CHECK(c1.frames == frames + 1, "%s: the clock stopped", pt_tracks[t].name);
    CHECK(vlen(c1.vel) < 0.1f, "%s: still moving after a respawn", pt_tracks[t].name);
    v3 at = c1.pos;
    for (int i = 0; i < 300; i++) car_step(&c1, IN_RESET);
    CHECK(vlen(vsub(c1.pos, at)) < 1.0f, "%s: a held key respawned again", pt_tracks[t].name);
    /* (and it drives off: 30 km/h within two seconds of gas) */
    float top = 0.0f;
    for (int i = 0; i < 2000; i++) car_step(&c1, IN_UP), top = pt_maxf(top, c1.speed);
    CHECK(top > 30.0f, "%s: stuck after a respawn (%.0f km/h at most)", pt_tracks[t].name, (double)top);
  }
}

/* ---------------------------------------------------------------- the whole app, through its keys */
static int app_phase;
static uint32_t to_pk(unsigned in) {
  uint32_t k = 0;
  if (in & IN_UP) k |= PK_UP;
  if (in & IN_DOWN) k |= PK_DOWN;
  if (in & IN_LEFT) k |= PK_LEFT;
  if (in & IN_RIGHT) k |= PK_RIGHT;
  if (in & IN_RESET) k |= PK_OK;
  return k;
}
static int loaded = -1;
/* Title: Play; Tracks: OK; the guide: OK three times; each track with its run, then Next track; after the last,
   Tracks, Back, Back, the quit question: Down, OK */
static uint32_t script_all(uint32_t n) {
  if (ui.screen == V_RACE) {
    int t = world_track_of(sv.p.track);
    if (loaded != t) route_load(t), loaded = t;
    return to_pk(route_keys(car.frames));
  }
  if (n & 1) return 0;              /* (keys go up between presses) */
  switch (ui.screen) {
    case V_TITLE: return app_phase ? PK_BACK : PK_OK;
    case V_TRACKS: return app_phase ? PK_BACK : PK_OK;
    case V_GUIDE: return PK_OK;
    case V_QUIT: return ui.sel ? PK_OK : PK_DOWN;
    case V_RESULT:
      if (world_track_of(sv.p.track) == PT_NTRACKS - 1) {
        app_phase = 1;
        return ui.sel == RES_TRACKS ? PK_OK : PK_DOWN;
      }
      return ui.sel == RES_NEXT ? PK_OK : PK_DOWN;
    default: return PK_BACK;
  }
}
static void reset_app(void) {
  memset(&ui, 0, sizeof ui);
  memset(&sv, 0, sizeof sv);
  memset(&car, 0, sizeof car);
  rd_detail = RD_LEVELS - 1;
  calls = 0, quit_at = 0;
  app_phase = 0, loaded = -1;
}

static void test_app(void) {
  forget_all();
  storage_full = false;
  reset_app();
  tick = 1, nap = 0, frame_gap = 2000;   /* (a physics frame each time round: the runs' keys land as recorded) */
  script = script_all;
  quit_at = 30000000;
  pt_app_main();
  CHECK(calls < quit_at, "the app didn't quit through its menus (screen %d, track %d, %u ms, checkpoint %d, at %.0f %.0f %.0f)",
        ui.screen, sv.p.track, car.frames, car.next_cp, (double)car.pos.x, (double)car.pos.y, (double)car.pos.z);
  pt_file f;
  bool ok = save_load(&f);
  CHECK(ok, "no save after the races");
  for (int t = 0; t < PT_NTRACKS && ok; t++)
    CHECK(f.p.best[pt_tracks[t].id] == pt_route_ms[t], "app: %s's best %u, its run %u", pt_tracks[t].name,
          f.p.best[pt_tracks[t].id], pt_route_ms[t]);
  CHECK(ok && f.p.finishes == PT_NTRACKS, "app: %u finishes", ok ? f.p.finishes : 0);
  CHECK(ok && f.p.guide == 1, "app: the guide wasn't marked read");
  /* ghosts: the last ones raced, as many as fit */
  ghosts_load();
  int kept = 0;
  ghost_entry g;
  for (int t = 0; t < PT_NTRACKS; t++)
    if (ghosts_find(pt_tracks[t].id, &g)) {
      kept++;
      CHECK(g.ms == pt_route_ms[t], "app: %s's ghost has %u ms", pt_tracks[t].name, g.ms);
    }
  uint32_t glen;
  CHECK(file_data(PT_GHOST_NAME, &glen) && glen <= PT_GHOST_BYTES, "app: the ghosts' file");
  CHECK(ghosts_find(pt_tracks[PT_NTRACKS - 1].id, &g) || pt_route_ms[PT_NTRACKS - 1] > 130000,
        "app: the last track's ghost is missing");
  printf("app: %d tracks through the menus, %d ghosts kept (%u bytes)\n", PT_NTRACKS, kept, glen);
}

/* the ghost follows the run it was made from */
static void test_ghost(void) {
  for (int t = 0; t < PT_NTRACKS; t++) {
    world_load(t);
    route_load(t);
    car_reset(&c1);
    ghost_rec_start(&rec);
    ghost_rec_add(&rec, c1.pos, c1.rot);
    static v3 path[6000];
    int np = 0;
    path[np++] = c1.pos;
    for (uint32_t f = 0; f < 600000 && !c1.finish; f++) {
      car_step(&c1, route_keys(f));
      if (!c1.finish && c1.frames % GHOST_STEP == 0) {
        ghost_rec_add(&rec, c1.pos, c1.rot);
        if (np < 6000) path[np++] = c1.pos;
      }
    }
    if (rec.full) {
      printf("%-9s ghost: %u ms is too long for a ghost\n", pt_tracks[t].name, c1.finish);
      CHECK(c1.finish > 100000, "%s: a ghost of %u ms didn't fit", pt_tracks[t].name, c1.finish);
      continue;
    }
    ghost_play_start(&gplay, rec.buf, rec.len, c1.finish);
    float worst = 0.0f;
    for (int i = 0; i + 1 < np; i++) {
      v3 p;
      qt q;
      bool on = ghost_at(&gplay, (uint32_t)i * GHOST_STEP, &p, &q);
      CHECK(on, "%s: no ghost at %d ms", pt_tracks[t].name, i * GHOST_STEP);
      if (!on) break;
      float e = vlen(vsub(p, path[i]));
      if (e > worst) worst = e;
    }
    CHECK(worst < 0.1f, "%s: the ghost is %.2f m off", pt_tracks[t].name, (double)worst);
  }
}

/* keys pressed one at a time (O OK, U D L R arrows, B Back, X Backspace, G gas for a second), then Home once
   the screen is reached */
static const char *seq;
static uint8_t target;
static uint32_t gas_until;
static uint32_t script_seq(uint32_t n) {
  if (n < gas_until) return PK_UP;
  if (n & 1) return 0;
  if (!*seq && ui.screen == target) return PK_HOME;
  char c = *seq ? *seq++ : 0;
  switch (c) {
    case 'O': return PK_OK;
    case 'U': return PK_UP;
    case 'D': return PK_DOWN;
    case 'L': return PK_LEFT;
    case 'R': return PK_RIGHT;
    case 'B': return PK_BACK;
    case 'X': return PK_RESTART;
    case 'G': gas_until = n + 200; return PK_UP;
    default: return 0;
  }
}
static void run_seq(const char *keys, uint8_t screen) {
  reset_app();
  tick = 5, nap = 1, frame_gap = 200;
  seq = keys, target = screen, gas_until = 0;
  script = script_seq;
  quit_at = 5000;
  pt_app_main();
}

static void test_restart_home(void) {
  /* Backspace in a race: the start again, the clock not running */
  forget_all();
  run_seq("OOOOOGX", V_RACE);
  v3 s0;
  qt q0;
  world_start(&s0, &q0);
  CHECK(ui.screen == V_RACE && car.frames == 0 && !ui.started, "restart: the race didn't start over (screen %d, %u frames)",
        ui.screen, car.frames);
  CHECK(vlen(vsub(car.pos, s0)) < 0.5f, "restart: the car isn't at the start");
  /* OK before the first checkpoint: the start again too */
  forget_all();
  run_seq("OOOOOGO", V_RACE);
  CHECK(ui.screen == V_RACE && car.frames == 0, "OK before a checkpoint didn't start over");
  /* Home: saved and out, from each screen */
  static const struct { const char *keys; uint8_t screen; } H[] = {
    {"", V_TITLE}, {"O", V_TRACKS}, {"DOR", V_CAR}, {"DDO", V_HELP}, {"OO", V_GUIDE}, {"OOOOOG", V_RACE},
    {"OOOOOGB", V_PAUSE}, {"OOOOOGBUO", V_LEAVE}, {"B", V_QUIT}, {"OOOOOGBDO", V_RACE},
  };
  for (unsigned i = 0; i < sizeof H / sizeof H[0]; i++) {
    forget_all();
    run_seq(H[i].keys, H[i].screen);
    pt_file f;
    CHECK(calls < quit_at && ui.screen == H[i].screen, "Home: \"%s\" didn't reach screen %d (%d)", H[i].keys, H[i].screen,
          ui.screen);
    CHECK(save_load(&f), "Home on screen %d didn't save", H[i].screen);
    if (H[i].screen == V_CAR) CHECK(f.p.paint == 1, "Home: the car's colour wasn't kept");
  }
  /* Quit game asks first: Back, Up (Quit game), OK, then Keep racing goes back */
  forget_all();
  run_seq("OOOOOGBUOO", V_RACE);
  CHECK(ui.screen == V_RACE, "Keep racing didn't go back to the race");
}

/* the saves: kept and read back, damaged files, the copy in the script, a full storage */
static void test_saves(void) {
  forget_all();
  storage_full = false;
  pt_file a, b;
  CHECK(!save_load(&a), "a save without files");
  pt_fresh(&a.p);
  for (int t = 0; t < PT_NOFFICIAL; t++) {
    a.p.best[t] = 30000u + (uint32_t)t * 1111u;
    for (int k = 0; k < 3; k++) a.p.split[t][k] = 5000u * (uint32_t)(k + 1) + (uint32_t)t;
  }
  a.p.finishes = 1234, a.p.track = 7, a.p.paint = 3, a.p.view = 1, a.p.guide = 1;
  CHECK(save_write(&a), "the save wasn't written");
  CHECK(save_load(&b) && !memcmp(&a.p, &b.p, sizeof a.p), "the save didn't read back");
  uint32_t n;
  uint8_t *d = file_data(PT_SAVE_NAME, &n);
  CHECK(d && n == sizeof(pt_file) && n == 768, "polytrack.sav is %u bytes", n);
  static uint8_t good[1024], copy[2048];
  memcpy(good, d, n);
  uint32_t cn;
  uint8_t *cp = file_data(PT_COPY_NAME, &cn);
  CHECK(cp && cn < sizeof copy, "no copy in polytrack_saves.py");
  memcpy(copy, cp, cn);
  /* every byte damaged in turn: the copy brings it back */
  int bad = 0;
  for (uint32_t i = 0; i < n; i++) {
    for (int bit = 0; bit < 8; bit += 3) {
      d = file_data(PT_SAVE_NAME, &n);
      memcpy(d, good, n);
      d[i] ^= (uint8_t)(1 << bit);
      memset(&b, 0, sizeof b);
      bool ok = save_load(&b);
      if (!ok || memcmp(&a.p, &b.p, sizeof a.p)) bad++;
      d = file_data(PT_SAVE_NAME, &n);
      if (memcmp(d, good, n)) bad++;   /* (put back) */
    }
  }
  CHECK(!bad, "%d damaged saves weren't mended from the copy", bad);
  /* both damaged: a fresh start, never wrong numbers */
  int wrong = 0;
  for (uint32_t i = 0; i < cn; i += 3) {
    d = file_data(PT_SAVE_NAME, &n);
    memcpy(d, good, n);
    d[100] ^= 0x10;
    uint8_t *c = file_data(PT_COPY_NAME, &cn);
    memcpy(c, copy, cn);
    c[i] ^= 0x04;
    memset(&b, 0, sizeof b);
    bool ok = save_load(&b);
    if (ok && memcmp(&a.p, &b.p, sizeof a.p)) wrong++;
    pt_profile z;
    pt_fresh(&z);
    if (!ok && memcmp(&b.p, &z, sizeof z)) wrong++;
  }
  CHECK(!wrong, "%d damaged saves read as something else", wrong);
  /* cut short, too long, another version, numbers out of range */
  forget_all();
  save_write(&a);
  forget(PT_COPY_NAME);
  d = file_data(PT_SAVE_NAME, &n);
  files[0].len = n - 1;
  CHECK(!save_load(&b), "a save cut short was read");
  forget_all();
  pt_file e = a;
  e.p.best[3] = PT_MAX_TIME + 1;
  save_write(&e);
  CHECK(!save_load(&b), "a time out of range was read");
  e = a;
  e.p.split[2][1] = 1;              /* (before the one before it) */
  save_write(&e);
  CHECK(!save_load(&b), "checkpoint times out of order were read");
  e = a;
  e.p.paint = PT_PAINTS;
  save_write(&e);
  CHECK(!save_load(&b), "a paint out of range was read");
  /* only the copy: the save comes back from it */
  forget_all();
  save_write(&a);
  forget(PT_SAVE_NAME);
  CHECK(save_load(&b) && !memcmp(&a.p, &b.p, sizeof a.p), "the copy didn't bring the save back");
  CHECK(file_data(PT_SAVE_NAME, &n), "the save wasn't put back from its copy");
  /* a full storage: the write says so, nothing breaks */
  forget_all();
  storage_full = true;
  CHECK(!save_write(&a), "a write to a full storage said it worked");
  CHECK(!ghosts_put(0, 1000, good, 100), "a ghost written to a full storage said it worked");
  storage_full = false;
  /* the app with a full storage: it races, finishes, says it couldn't save */
  forget_all();
  reset_app();
  storage_full = true;
  tick = 1, nap = 0, frame_gap = 2000;
  script = script_all;
  sv.p.track = 0;
  quit_at = 120000;
  pt_app_main();
  CHECK(ui.save_failed, "the app didn't see the full storage");
  storage_full = false;
}

/* the ghosts' file: the last raced first, within 12 KB; damaged: gone */
static void test_ghost_file(void) {
  forget_all();
  ghosts_load();
  ghost_entry g;
  CHECK(!ghosts_find(0, &g), "a ghost without a file");
  static uint8_t data[PT_GHOST_MAX];
  for (int i = 0; i < PT_GHOST_MAX; i++) data[i] = (uint8_t)(i * 7 + 3);
  for (int t = 0; t < PT_NOFFICIAL; t++) {
    uint16_t len = (uint16_t)(1500 + t * 300);
    CHECK(ghosts_put(t, 40000u + (uint32_t)t, data, len), "ghost %d not written", t);
    CHECK(ghosts_find(t, &g) && g.len == len && g.ms == 40000u + (uint32_t)t && !memcmp(g.data, data, len),
          "ghost %d didn't read back", t);
  }
  uint32_t n;
  uint8_t *d = file_data(PT_GHOST_NAME, &n);
  CHECK(d && n <= PT_GHOST_BYTES, "the ghosts' file is %u bytes", n);
  ghosts_load();
  CHECK(ghosts_find(PT_NOFFICIAL - 1, &g) && !ghosts_find(0, &g), "the ghosts kept aren't the last ones raced");
  /* a long ghost pushes the others out, a short one keeps them */
  CHECK(ghosts_put(5, 99999, data, PT_GHOST_MAX), "the longest ghost wasn't kept");
  CHECK(ghosts_find(5, &g) && g.len == PT_GHOST_MAX, "the longest ghost didn't read back");
  /* damaged: every byte in turn, no ghost read wrong */
  d = file_data(PT_GHOST_NAME, &n);
  static uint8_t good[PT_GHOST_BYTES];
  memcpy(good, d, n);
  int wrong = 0;
  for (uint32_t i = 0; i < n; i += 37) {
    d = file_data(PT_GHOST_NAME, &n);
    memcpy(d, good, n);
    d[i] ^= 0x21;
    ghosts_load();
    if (ghosts_find(5, &g)) wrong++;
  }
  CHECK(!wrong, "%d damaged ghost files were read", wrong);
  d = file_data(PT_GHOST_NAME, &n);
  memcpy(d, good, n);
  ghosts_load();
  CHECK(ghosts_find(5, &g), "the ghosts' file wasn't read back");
}

/* random keys: anything goes, nothing breaks, the save stays good */
static uint32_t rng = 12345;
static uint32_t rnd(void) { return rng = rng * 1103515245u + 12345u, rng >> 8; }
static uint32_t held;
static uint32_t script_random(uint32_t n) {
  if (n % 20 == 0) {
    static const uint32_t K[] = {PK_OK, PK_UP, PK_DOWN, PK_LEFT, PK_RIGHT, PK_BACK, PK_RESTART, PK_VIEW, PK_UP | PK_LEFT,
                                 PK_UP | PK_RIGHT, PK_UP, PK_UP, 0, 0};
    held = K[rnd() % (sizeof K / sizeof K[0])];
  }
  return held;
}
static void test_random(int sessions) {
  int bad = 0;
  for (int s = 0; s < sessions; s++) {
    if (s % 50 == 0) forget_all();
    reset_app();
    rng = 777u + (uint32_t)s * 7919u;
    tick = 5, nap = 1, frame_gap = 400;
    script = script_random;
    quit_at = 1500 + rnd() % 3000;
    pt_app_main();
    pt_file f;
    uint32_t n;
    if (file_data(PT_SAVE_NAME, &n) && !save_load(&f)) bad++;
  }
  CHECK(!bad, "%d random sessions left a bad save", bad);
  printf("random keys: %d sessions\n", sessions);
}

/* ONLY="saves ghost": the parts named, else all */
static bool want(const char *only, const char *name) {
  if (!only) return true;
  size_t n = strlen(name);
  for (const char *p = only; (p = strstr(p, name)); p += n)
    if ((p == only || p[-1] == ' ' || p[-1] == ',') && (p[n] == 0 || p[n] == ' ' || p[n] == ',')) return true;
  return false;
}

int main(int argc, char **argv) {
  if (argc < 3) {
    printf("play test|shots|view|film|probe DIR ...\n");
    return 2;
  }
  const char *dir = argv[2];
  if (!strcmp(argv[1], "view")) {
    int t = argc > 3 ? atoi(argv[3]) : 0;
    uint32_t ms = argc > 4 ? (uint32_t)atoi(argv[4]) : 0;
    world_load(t);
    route_load(t);
    car_reset(&car);
    chase_reset(&chase, car.pos, car.rot);
    for (uint32_t f = 0; f < ms; f++) {
      car_step(&car, route_keys(f));
      if (f % 33 == 0) chase_update(&chase, &cam, 0.033f, car.pos, car.rot, car.speed);
    }
    sv.p.track = pt_tracks[t].id;
    rd_detail = argc > 5 ? atoi(argv[5]) : RD_LEVELS - 1;
    render_race(&car, &chase, 0.0f);
    printf("track %s frame %u pos %.2f %.2f %.2f speed %.1f cp %d tris %d (mountains %d, chunks %d)%s\n", pt_tracks[t].name, car.frames,
           (double)car.pos.x, (double)car.pos.y, (double)car.pos.z, (double)car.speed, car.next_cp, rd_tris, rd_mtris, rd_chunks,
           rd_dropped ? " (dropped)" : "");
    shot(dir, "view");
    return 0;
  }
  if (!strcmp(argv[1], "probe")) {
    int t = argc > 3 ? atoi(argv[3]) : 0;
    uint32_t ms = argc > 4 ? (uint32_t)atoi(argv[4]) : 0;
    unsigned keys = argc > 5 ? (unsigned)atoi(argv[5]) : IN_UP;
    world_load(t);
    route_load(t);
    car_reset(&car);
    for (uint32_t f = 0; f < ms; f++) car_step(&car, route_keys(f));
    for (int f = 0; f <= 1000; f++) {
      if (f % 100 == 0) {
        printf("f %u pos %.2f %.2f %.2f v %.2f %.2f %.2f ang %.2f %.2f %.2f spd %.1f cp %d cache %d up %.2f %.2f %.2f\n",
               car.frames, (double)car.pos.x, (double)car.pos.y, (double)car.pos.z, (double)car.vel.x, (double)car.vel.y,
               (double)car.vel.z, (double)car.ang.x, (double)car.ang.y, (double)car.ang.z, (double)car.speed, car.next_cp,
               car.ncache, (double)car.basis.r[0].y, (double)car.basis.r[1].y, (double)car.basis.r[2].y);
        for (int i = 0; i < 4; i++)
          printf("   w%d contact %d susp %.3f force %.0f skid %.2f\n", i, car.w[i].contact, (double)car.w[i].susp,
                 (double)car.w[i].force, (double)car.w[i].skid);
      }
      car_step(&car, keys);
    }
    return 0;
  }
  if (!strcmp(argv[1], "shots")) {
    /* every screen: play shots DIR */
    memset(&sv, 0, sizeof sv);
    pt_fresh(&sv.p);
    sv.p.guide = 1;
    for (int t = 0; t < PT_NTRACKS; t++)
      if (t % 3 != 2) sv.p.best[pt_tracks[t].id] = 31000u + (uint32_t)t * 2345u;
    rd_detail = RD_LEVELS - 1;
    world_load(0);
    car_reset(&car);
    look = car_look_of(&car);
    memset(&ui, 0, sizeof ui);
    static const struct { uint8_t screen, sel, page, tab; const char *name; } S[] = {
      {V_TITLE, 0, 0, 0, "title"}, {V_QUIT, 1, 0, 0, "quit"}, {V_TRACKS, 0, 0, 0, "tracks"},
      {V_TRACKS, 0, 0, 2, "tracks_desert"}, {V_CAR, 0, 0, 0, "car"}, {V_GUIDE, 0, 0, 0, "guide"},
      {V_HELP, 0, 1, 0, "help2"}, {V_HELP, 0, 2, 0, "help3"},
    };
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) {
      ui.screen = S[i].screen, ui.sel = S[i].sel, ui.page = S[i].page, ui.tab = S[i].tab;
      ui.clock = 7000;
      sv.p.paint = S[i].screen == V_CAR ? 1 : 0;
      look.paint = sv.p.paint;
      chase_update(&chase, &cam, 0.0f, look.pos, look.rot, 0.0f);
      pt_render(&sv, &car, &cam, &look, NULL, &ui);
      shot(dir, S[i].name);
    }
    /* the race: Summer 1, its run some way on, then the pause, leaving, the finish */
    world_load(0);
    route_load(0);
    car_reset(&car);
    chase_reset(&chase, car.pos, car.rot);
    memset(&ui, 0, sizeof ui);
    ui.screen = V_RACE;
    render_race(&car, &chase, 0.0f);
    ui.started = 0;
    pt_render(&sv, &car, &cam, &look, NULL, &ui);
    shot(dir, "start");
    uint32_t at = argc > 3 ? (uint32_t)atoi(argv[3]) : 12000;
    for (uint32_t f = 0; f < at; f++) {
      car_step(&car, route_keys(f));
      if (f % 33 == 0) chase_update(&chase, &cam, 0.033f, car.pos, car.rot, car.speed);
    }
    ui.clock = 100000, ui.split_at = ui.clock - 1000, ui.split_cp = 0, ui.split_diff = -1234;
    render_race(&car, &chase, 0.0f);
    shot(dir, "race");
    ui.screen = V_PAUSE, ui.sel = 0;
    pt_render(&sv, &car, &cam, &look, NULL, &ui);
    shot(dir, "pause");
    ui.screen = V_LEAVE, ui.sel = 0;
    pt_render(&sv, &car, &cam, &look, NULL, &ui);
    shot(dir, "leave");
    while (!car.finish && car.frames < 600000) car_step(&car, route_keys(car.frames));
    for (int i = 0; i < 60; i++) chase_update(&chase, &cam, 0.033f, car.pos, car.rot, car.speed);
    ui.screen = V_RESULT, ui.sel = 0, ui.new_record = 1, ui.finish_diff = -2345, ui.finish_at = 1, ui.split_at = 0;
    pt_render(&sv, &car, &cam, &look, NULL, &ui);
    shot(dir, "result");
    printf("shots in %s\n", dir);
    return 0;
  }
  if (!strcmp(argv[1], "cam")) {
    /* a picture from anywhere: play cam DIR T X Y Z TX TY TZ */
    int t = atoi(argv[3]);
    v3 p = V3((float)atof(argv[4]), (float)atof(argv[5]), (float)atof(argv[6]));
    v3 at = V3((float)atof(argv[7]), (float)atof(argv[8]), (float)atof(argv[9]));
    world_load(t);
    camera_t c;
    c.pos = p, c.fwd = vnorm(vsub(at, p));
    c.right = vnorm(vcross(c.fwd, V3(0.0f, 1.0f, 0.0f)));
    c.up = vcross(c.right, c.fwd);
    c.fov = 70.0f;
    rd_detail = RD_LEVELS - 1;
    rd_begin(&c, W.t->env, W.t->sun, false);
    rd_track();
    color_t *old = gfx_buf;
    static color_t st[320 * 24];
    gfx_buf = st;
    for (int y = 0; y < 240; y += 24) {
      gfx_y0 = y, gfx_y1 = y + 24;
      rd_draw();
      plat_push(0, y, 320, 24, st);
    }
    gfx_buf = old;
    shot(dir, "cam");
    return 0;
  }
  if (!strcmp(argv[1], "film")) {
    int t = argc > 3 ? atoi(argv[3]) : 0;
    uint32_t ms = argc > 4 ? (uint32_t)atoi(argv[4]) : 10000, step = argc > 5 ? (uint32_t)atoi(argv[5]) : 40;
    world_load(t);
    route_load(t);
    car_reset(&car);
    chase_reset(&chase, car.pos, car.rot);
    sv.p.track = pt_tracks[t].id;
    rd_detail = RD_LEVELS - 1;
    int n = 0;
    for (uint32_t f = 0; f < ms; f++) {
      car_step(&car, route_keys(f));
      if (f % step == 0) {
        render_race(&car, &chase, (float)step / 1000.0f);
        char path[512];
        snprintf(path, sizeof path, "%s/%06d_%06u.raw", dir, n++, f);
        FILE *o = fopen(path, "wb");
        if (!o) return 2;
        fwrite(fb, 1, sizeof fb, o);
        fclose(o);
      }
    }
    return 0;
  }
  if (!strcmp(argv[1], "test")) {
    const char *only = getenv("ONLY");
#define PART(name, call) if (want(only, name)) { call; fflush(stdout); }
    PART("data", test_data());
    PART("gather", test_gather());
    PART("pictures", test_pictures());
    PART("runs", test_runs());
    PART("checkpoints", test_checkpoints());
    PART("respawn", test_respawn());
    PART("ghost", test_ghost());
    PART("saves", test_saves());
    PART("ghostfile", test_ghost_file());
    PART("restart", test_restart_home());
    PART("app", test_app());
    PART("random", test_random(300));
    if (fails) printf("%d of %d checks FAILED\n", fails, checks);
    else printf("all good (%d checks)\n", checks);
    return fails ? 1 : 0;
  }
  return 2;
}
