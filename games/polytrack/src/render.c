/* PolyTrack's picture (render.h). A frame is set up once: the mountains, the track and the cars are turned into the
 * camera's space, cut at the near plane, lit (Three.js' hemisphere light and sun, as the game) and kept as screen
 * triangles with their depth. The track is drawn whole, to the horizon: each of its 40 m cells near the camera as its
 * parts (each cut into 20 m chunks), every other one as the track's far picture (tools/shrink.py, build_far: the
 * parts of the cell made one simplified mesh). rd_draw then fills a strip of rows at a time: the sky and the ground,
 * the mountains behind everything, then every other triangle crossing the strip with a depth buffer, the near ones
 * always in front of the far ones (each in its own half of the depths), then the shadow. */
#include <string.h>
#if defined(__ARM_FEATURE_SIMD32) && defined(PLATFORM_DEVICE)
#define SIMD 1   /* the DSP: two pixels' depths compared and picked at once (rows_z) */
#endif
#include "../../../launcher/src/gfx.h"
#include "data.h"
#include "render.h"

#define CX 160.0f
#define CY 120.0f
#define NEAR 0.5f        /* the near plane; the depth near: NEAR/z */
#define FAR_K 8.0f       /* the depth far: FAR_K/z (from FAR_K m on, all the far picture is) */
#define MAX_TRIS RD_MAX_TRIS
#define MAX_VIS 200
#define GUARD 1500.0f
#define STRIP_ROWS 24
#define ZNEAR 32768      /* the near triangles' depths: from here up, to ZNEAR + ZSPAN; the far ones' below */
#define ZSPAN 32703      /* (64 short of the top: raster's rows_z keeps them in range by themselves) */

enum { RK_SOLID, RK_GHOST, RK_SHADOW, RK_BACK, RK_FAR };

typedef struct {
  int16_t x[3], y[3];               /* 1/16 pixel, top to bottom */
  uint16_t w[3];                    /* depth: ZNEAR + ZSPAN NEAR/z (near), 32767 FAR_K/z (far) */
  uint16_t c;
  uint8_t kind, pad;
} tri;

/* the triangles: the track's from the front (the near chunks, then the far picture), the cars', their shadow and the
   mountains from the back (tris[MAX_TRIS - 1] first), so that when there is no more room it is the far picture that
   goes */
static tri tris[MAX_TRIS];
static int ntris, nback, nmount0, nmount1;   /* (the back ones nmount0 .. nmount1 - 1 are the mountains) */
static bool to_back;
int rd_tris, rd_dropped, rd_mtris, rd_chunks, rd_far;
int rd_detail = RD_LEVELS - 1, rd_ease;
float rd_near_fix;
int rd_only_cell;
static int qcur = RD_LEVELS - 1;    /* the quality of the frame being made */
/* the picture's quality, lowest first: how far the track keeps its parts' own shape (the far picture beyond), the
   mountains' detail. Always the whole screen, the whole track */
static const float NEAR_R[RD_LEVELS] = {35.0f, 45.0f, 60.0f, 75.0f, 90.0f, 110.0f, 135.0f};

/* the camera */
static camera_t C;
static float focal, near_r;
static float px_n[2], py_n[2];      /* the side planes */
static int env_now;
static float wk, wbase, wspan;      /* the depth being made: wk/z, from wbase, wspan for 1 */
/* the light */
static v3 sun, up_c, sun_c;         /* (the world's up and the sun in the camera's space) */
static float hemi_sky[3], hemi_ground[3];
static float matlin[3][PT_NMAT][3], custom_lin[9][3], ground_lin[3][3];
static float lA[3], lB[3];          /* a face's light: lA + lB n.y + LK max(0, n.sun) (lit) */
#define LK (4.7f / PT_PI)
static uint8_t srgb[1025];
/* the sky and the ground (background), 256 steps from straight down to straight up: built for each frame on its first
   strip (back_build), in pt_scratch (free once the frame's triangles are made, until the next frame's physics), two
   pixels a word for each row of a pair, their colours ordered-dithered (2 x 2) between RGB565's steps, so that the
   sky's long gradient has no bands */
#define back_lut ((uint32_t (*)[256])pt_scratch)
static float back_g[3];             /* the lit ground's colour */
static bool back_new;
static float fog_rgb[3];
static int fog_c[3];

const uint32_t rd_paints[8] = {0x990000, 0x003399, 0x00802B, 0x5C0099, 0x994C00, 0x007A7A, 0x262626, 0x8C8C8C};

/* ------------------------------------------------------------------ colours */
static float lin_of(int c8) {
  float c = (float)c8 / 255.0f;
  return c <= 0.04045f ? c / 12.92f : pt_powf((c + 0.055f) / 1.055f, 2.4f);
}
static void hex_lin(uint32_t h, float *o) {
  o[0] = lin_of((int)(h >> 16 & 255)), o[1] = lin_of((int)(h >> 8 & 255)), o[2] = lin_of((int)(h & 255));
}
PT_COLD static void color_setup(void) {
  static int done;
  if (done) return;
  done = 1;
  for (int i = 0; i <= 1024; i++) {
    float l = (float)i / 1024.0f;
    float s = l <= 0.0031308f ? l * 12.92f : 1.055f * pt_powf(l, 1.0f / 2.4f) - 0.055f;
    int v = (int)(s * 255.0f + 0.5f);
    srgb[i] = (uint8_t)(v > 255 ? 255 : v < 0 ? 0 : v);
  }
  for (int e = 0; e < 3; e++)
    for (int m = 0; m < PT_NMAT; m++)
      for (int k = 0; k < 3; k++) matlin[e][m][k] = (float)pt_envmat[(e * PT_NMAT + m) * 3 + k] / 4096.0f;
  for (int i = 0; i < 9; i++)
    for (int k = 0; k < 3; k++) custom_lin[i][k] = (float)pt_custom[i * 3 + k] / 4096.0f;
  hex_lin(0x355638, ground_lin[0]);
  hex_lin(0xA8A8A8, ground_lin[1]);
  hex_lin(0xAA7942, ground_lin[2]);
  hex_lin(0x3B618D, hemi_sky);
  hex_lin(0xB2C0C3, hemi_ground);
}
static int enc(float l) {
  int i = (int)(l * 1024.0f);
  return srgb[i < 0 ? 0 : i > 1024 ? 1024 : i];
}
static uint16_t rgb565(int r, int g, int b) { return (uint16_t)((r & 0xF8) << 8 | (g & 0xFC) << 3 | b >> 3); }

/* Three.js' light on a flat face: base/pi (4.7 hemisphere(n) + 4.7 max(0, n.sun)) (ny: the face's unit normal's height,
   d: its n.sun), then the fade to the haze far away (t 0..256) */
static uint16_t lit(const float *base, float ny, float d, int t) {
  if (d < 0.0f) d = 0.0f;
  d *= LK;
  int c[3];
  for (int k = 0; k < 3; k++) {
    c[k] = enc(base[k] * (lA[k] + lB[k] * ny + d));
    if (t) c[k] += (fog_c[k] - c[k]) * t >> 8;
  }
  return rgb565(c[0], c[1], c[2]);
}
/* a face's light from its normal n in the camera's space (any length) */
static uint16_t lit_cam(const float *base, v3 n, int t) {
  float l2 = vlen2(n);
  if (!(l2 > 0.0f)) return lit(base, 1.0f, 0.0f, t);
  float il = 1.0f / pt_sqrtf(l2);
  return lit(base, vdot(n, up_c) * il, vdot(n, sun_c) * il, t);
}
/* the haze: none to FOG0 m, then up to FOG_MAX/256 at FOG1 m */
#define FOG0 140.0f
#define FOG1 1100.0f
#define FOG_MAX 150
static int fog_at(float d) {
  if (d <= FOG0) return 0;
  int t = (int)((d - FOG0) * ((float)FOG_MAX / (FOG1 - FOG0)));
  return t > FOG_MAX ? FOG_MAX : t;
}

/* ------------------------------------------------------------------ cameras */
static void look_at(camera_t *cam, v3 eye, v3 target) {
  /* Three.js' lookAt with the world's up */
  v3 z = vsub(eye, target);
  if (vlen2(z) == 0.0f) z = V3(0.0f, 0.0f, 1.0f);
  z = vnorm(z);
  v3 up = V3(0.0f, 1.0f, 0.0f);
  v3 x = vcross(up, z);
  if (vlen2(x) == 0.0f) {
    z.z += pt_absf(up.z) == 1.0f ? 0.0001f : 0.0f;
    z.x += pt_absf(up.z) == 1.0f ? 0.0f : 0.0001f;
    z = vnorm(z);
    x = vcross(up, z);
  }
  x = vnorm(x);
  cam->pos = eye;
  cam->right = x;
  cam->up = vcross(z, x);
  cam->fwd = vneg(z);
}

PT_COLD void chase_reset(chase_t *ch, v3 pos, qt rot) {
  ch->anchor = vadd(qrot(rot, V3(1e-5f, 0.0f, -1.0f)), pos);
  ch->up = qrot(rot, V3(0.0f, 1.0f, 0.0f));
}

void chase_update(chase_t *ch, camera_t *cam, float dt, v3 pos, qt rot, float kmh) {
  v3 r = qrot(rot, V3(0.0f, 1.0f, 0.0f));
  float a = pt_minf(1.0f, 5.0f * dt);
  ch->up = vadd(vmul(r, a), vmul(ch->up, 1.0f - a));
  v3 s = vnorm(vsub(pos, ch->anchor));
  v3 eye = vadd(vsub(pos, vmul(s, 5.5f)), vmul(ch->up, 2.0f));
  if (eye.y < 0.25f) eye.y = 0.25f;
  look_at(cam, eye, vadd(pos, vmul(ch->up, 1.8f)));
  ch->anchor = vsub(pos, vmul(s, 5.5f));
  cam->fov = 70.0f + 30.0f * (1.0f - pt_expf(-pt_absf(kmh) / 200.0f));
}

void cockpit_camera(camera_t *cam, v3 pos, qt rot, float kmh) {
  m3 m;
  qmat(rot, &m);
  cam->pos = vadd(pos, mrow(&m, V3(0.0f, 1.1f, 0.4f)));
  /* the car's turn, then half a turn round y: the camera looks along the car's forward */
  cam->right = vneg(mcolumn(&m, 0));
  cam->up = mcolumn(&m, 1);
  cam->fwd = mcolumn(&m, 2);
  cam->fov = 70.0f + 10.0f * (1.0f - pt_expf(-pt_absf(kmh) / 200.0f));
}

/* ------------------------------------------------------------------ triangles */
typedef struct { float x, y, w; } sv;

static void store(const sv *a, const sv *b, const sv *c, uint16_t col, int kind) {
  const sv *p0 = a, *p1 = b, *p2 = c, *s;
  if (p0->y > p1->y) s = p0, p0 = p1, p1 = s;
  if (p1->y > p2->y) s = p1, p1 = p2, p2 = s;
  if (p0->y > p1->y) s = p0, p0 = p1, p1 = s;
  /* (in 1/16 pixel: the rows and the columns whose middles it may cover) */
  int Y0 = (int)(p0->y * 16.0f), Y2 = (int)(p2->y * 16.0f);
  int ta = (Y0 + 7) >> 4, tb = (Y2 + 7) >> 4;
  if (tb <= ta || tb <= 0 || ta >= 240) return;
  int X0 = (int)(p0->x * 16.0f), X1 = (int)(p1->x * 16.0f), X2 = (int)(p2->x * 16.0f);
  int xl = X0 < X1 ? X0 : X1, xr = X0 < X1 ? X1 : X0;
  if (X2 < xl) xl = X2;
  if (X2 > xr) xr = X2;
  int pa = (xl + 7) >> 4, pb = (xr + 7) >> 4;
  if (pb <= pa || pb <= 0 || pa >= SCREEN_W) return;
  if (ntris + nback >= MAX_TRIS) {
    rd_dropped = 1;
    return;
  }
  tri *t = to_back ? &tris[MAX_TRIS - 1 - nback++] : &tris[ntris++];
  t->x[0] = (int16_t)X0, t->x[1] = (int16_t)X1, t->x[2] = (int16_t)X2;
  t->y[0] = (int16_t)Y0, t->y[1] = (int16_t)(int)(p1->y * 16.0f), t->y[2] = (int16_t)Y2;
  const sv *p[3] = {p0, p1, p2};
  for (int i = 0; i < 3; i++) {
    float w = p[i]->w;
    w = w < 0.0f ? 0.0f : w > 1.0f ? 1.0f : w;
    t->w[i] = (uint16_t)(wbase + w * wspan);
  }
  t->c = col, t->kind = (uint8_t)kind;
}

static void screen_poly(sv *v, int n, uint16_t col, int kind) {
  bool out = false;
  for (int i = 0; i < n; i++)
    if (v[i].x < -GUARD || v[i].x > 320.0f + GUARD || v[i].y < -GUARD || v[i].y > 240.0f + GUARD) out = true;
  if (out) {
    static const float LIM[4] = {-GUARD, 320.0f + GUARD, -GUARD, 240.0f + GUARD};
    sv buf[2][10];
    int m = n, cur = 0;
    memcpy(buf[0], v, sizeof(sv) * (size_t)n);
    for (int e = 0; e < 4 && m; e++) {
      sv *in = buf[cur], *o = buf[cur ^ 1];
      int k = 0;
      for (int i = 0; i < m; i++) {
        sv *A = &in[i], *B = &in[(i + 1) % m];
        float a = e < 2 ? A->x : A->y, b = e < 2 ? B->x : B->y;
        bool ain = (e & 1) ? a <= LIM[e] : a >= LIM[e], bin = (e & 1) ? b <= LIM[e] : b >= LIM[e];
        if (ain && k < 10) o[k++] = *A;
        if (ain != bin && k < 10) {
          float t = (LIM[e] - a) / (b - a);
          sv q = {A->x + (B->x - A->x) * t, A->y + (B->y - A->y) * t, A->w + (B->w - A->w) * t};
          o[k++] = q;
        }
      }
      m = k, cur ^= 1;
    }
    for (int i = 1; i + 1 < m; i++) store(&buf[cur][0], &buf[cur][i], &buf[cur][i + 1], col, kind);
    return;
  }
  for (int i = 1; i + 1 < n; i++) store(&v[0], &v[i], &v[i + 1], col, kind);
}

static inline void project(v3 q, sv *s) {
  float inv = 1.0f / q.z;
  s->x = CX + q.x * focal * inv, s->y = CY - q.y * focal * inv, s->w = wk * inv;
}

/* a triangle in the camera's space, cut at the near plane, projected */
static void cam_tri(v3 a, v3 b, v3 c, uint16_t col, int kind) {
  v3 p[3] = {a, b, c}, q[4];
  int m = 0;
  for (int i = 0; i < 3; i++) {
    const v3 *A = &p[i], *B = &p[(i + 1) % 3];
    bool ain = A->z >= NEAR, bin = B->z >= NEAR;
    if (ain) q[m++] = *A;
    if (ain != bin) {
      float t = (NEAR - A->z) / (B->z - A->z);
      q[m++] = V3(A->x + (B->x - A->x) * t, A->y + (B->y - A->y) * t, NEAR);
    }
  }
  if (m < 3) return;
  sv s[4];
  for (int i = 0; i < m; i++) project(q[i], &s[i]);
  screen_poly(s, m, col, kind);
}

/* a point on the screen: x, y in 1/16 pixel, its depth as kept (tri.w), and where it is: before the near plane (PV_NEAR,
   nothing else then), left of, right of, above, below the screen, or out of the guard band (its x and y not kept) */
typedef struct { int16_t x, y; uint16_t w; uint8_t code, pad; } pv;
enum { PV_NEAR = 1, PV_L = 2, PV_R = 4, PV_T = 8, PV_B = 16, PV_GUARD = 32 };

static inline void project_pv(v3 p, pv *o) {
  if (p.z < NEAR) {
    o->code = PV_NEAR;
    return;
  }
  float inv = 1.0f / p.z, fi = focal * inv;
  float x = CX + p.x * fi, y = CY - p.y * fi;
  int code = (x < 0.0f ? PV_L : 0) | (x > 320.0f ? PV_R : 0) | (y < 0.0f ? PV_T : 0) | (y > 240.0f ? PV_B : 0);
  if (x < -GUARD || x > 320.0f + GUARD || y < -GUARD || y > 240.0f + GUARD) code |= PV_GUARD;
  else o->x = (int16_t)(int)(x * 16.0f), o->y = (int16_t)(int)(y * 16.0f);
  float w = wk * inv;
  o->w = (uint16_t)(wbase + (w > 1.0f ? 1.0f : w) * wspan);
  o->code = (uint8_t)code;
}

/* a triangle of points on the screen, all within the guard band */
static void store_pv(const pv *p0, const pv *p1, const pv *p2, uint16_t col, int kind) {
  const pv *s;
  if (p0->y > p1->y) s = p0, p0 = p1, p1 = s;
  if (p1->y > p2->y) s = p1, p1 = p2, p2 = s;
  if (p0->y > p1->y) s = p0, p0 = p1, p1 = s;
  int ta = (p0->y + 7) >> 4, tb = (p2->y + 7) >> 4;
  if (tb <= ta || tb <= 0 || ta >= 240) return;
  int xl = p0->x, xr = p0->x;
  if (p1->x < xl) xl = p1->x;
  if (p1->x > xr) xr = p1->x;
  if (p2->x < xl) xl = p2->x;
  if (p2->x > xr) xr = p2->x;
  int pa = (xl + 7) >> 4, pb = (xr + 7) >> 4;
  if (pb <= pa || pb <= 0 || pa >= SCREEN_W) return;
  if (ntris + nback >= MAX_TRIS) {
    rd_dropped = 1;
    return;
  }
  tri *t = to_back ? &tris[MAX_TRIS - 1 - nback++] : &tris[ntris++];
  t->x[0] = p0->x, t->x[1] = p1->x, t->x[2] = p2->x;
  t->y[0] = p0->y, t->y[1] = p1->y, t->y[2] = p2->y;
  t->w[0] = p0->w, t->w[1] = p1->w, t->w[2] = p2->w;
  t->c = col, t->kind = (uint8_t)kind;
}

/* a face whose corners are in the camera's space (a, b, c) and on the screen: as it is, or cut */
static inline void put_tri(v3 a, v3 b, v3 c, const pv *sa, const pv *sb, const pv *sc, uint16_t col, int kind) {
  if ((sa->code | sb->code | sc->code) & (PV_NEAR | PV_GUARD)) cam_tri(a, b, c, col, kind);
  else store_pv(sa, sb, sc, col, kind);
}
/* (all past the near plane, and off the screen on one side) */
static inline bool off_screen(const pv *a, const pv *b, const pv *c) {
  return (a->code & b->code & c->code & (PV_L | PV_R | PV_T | PV_B)) != 0;
}

static v3 to_cam(v3 w) {
  v3 d = vsub(w, C.pos);
  return V3(vdot(d, C.right), vdot(d, C.up), vdot(d, C.fwd));
}

static bool sphere_visible(v3 c, float r) {
  if (c.z + r < NEAR) return false;
  if (c.x * px_n[0] - c.z * px_n[1] > r) return false;
  if (-c.x * px_n[0] - c.z * px_n[1] > r) return false;
  if (c.y * py_n[0] - c.z * py_n[1] > r) return false;
  if (-c.y * py_n[0] - c.z * py_n[1] > r) return false;
  return true;
}

/* ------------------------------------------------------------------ the frame */
void rd_begin(const camera_t *cam, int env, int sun_byte, bool sky_only) {
  color_setup();
  C = *cam;
  env_now = env;
  ntris = nback = nmount0 = nmount1 = 0, rd_dropped = 0, to_back = true;
  wk = NEAR, wbase = ZNEAR, wspan = ZSPAN;
  float half = C.fov * 0.5f * (PT_PI / 180.0f);
  focal = CY * pt_cosf(half) / pt_sinf(half);
  int q = rd_detail - rd_ease;
  q = q < 0 ? 0 : q >= RD_LEVELS ? RD_LEVELS - 1 : q;
  qcur = q;
  near_r = rd_near_fix > 0.0f ? rd_near_fix : NEAR_R[q];
  float l = pt_sqrtf(focal * focal + CX * CX);
  px_n[0] = focal / l, px_n[1] = CX / l;
  l = pt_sqrtf(focal * focal + CY * CY);
  py_n[0] = focal / l, py_n[1] = CY / l;
  float a = 2.0f * (float)sun_byte * (PT_PI / 180.0f);
  sun = vnorm(V3(pt_cosf(a), 0.78f, pt_sinf(a)));
  up_c = V3(C.right.y, C.up.y, C.fwd.y);
  sun_c = V3(vdot(sun, C.right), vdot(sun, C.up), vdot(sun, C.fwd));
  for (int k = 0; k < 3; k++) {
    lA[k] = (hemi_ground[k] + (hemi_sky[k] - hemi_ground[k]) * 0.5f) * LK;
    lB[k] = (hemi_sky[k] - hemi_ground[k]) * 0.5f * LK;
  }
  /* the background: the sky dome (horizon white, zenith (5, 140, 255)) above, the lit ground below, fading into
     the haze (#9bd1ff) with distance */
  float g[3];
  for (int k = 0; k < 3; k++) {
    float e = (hemi_sky[k] + sun.y) * LK;
    g[k] = ground_lin[env][k] * e;
  }
  float hz[3];
  hex_lin(0x9BD1FF, hz);
  /* (the far track fades to the ground's colour seen far off) */
  for (int k = 0; k < 3; k++) fog_rgb[k] = g[k] + (hz[k] - g[k]) * 0.18f, fog_c[k] = enc(fog_rgb[k]);
  for (int k = 0; k < 3; k++) back_g[k] = g[k];
  back_new = true;
  (void)sky_only;
}

/* ------------------------------------------------------------------ the track */
/* (the vertices of a piece in the camera's space, and on the screen (w < 0: before the near plane): in pt_scratch,
   which the physics uses too, never at the same time) */
#define cv ((v3 *)pt_scratch)
#define cs ((pv *)(pt_scratch + 768))
_Static_assert(sizeof(v3) * 256 + sizeof(pv) * 256 <= sizeof pt_scratch, "pt_scratch");

static inline void vert(int k, float x, float y, float z, const float M[3][3], v3 t) {
  v3 p = V3(M[0][0] * x + M[0][1] * y + M[0][2] * z + t.x, M[1][0] * x + M[1][1] * y + M[1][2] * z + t.y,
            M[2][0] * x + M[2][1] * y + M[2][2] * z + t.z);
  cv[k] = p;
  /* (projected once here, for all the triangles that share it) */
  project_pv(p, &cs[k]);
}

/* a face (corners in cv, cs): unless it turns its back or is off the screen, lit and kept */
static inline void face(int i0, int i1, int i2, const float *base, int fade, int kind) {
  v3 a = cv[i0], b = cv[i1], c = cv[i2];
  /* back faces: the normal from the corners (front faces counter-clockwise in the world; the camera's axes are
     left-handed, so the cross product in its space turns round) */
  v3 n = vcross(vsub(c, a), vsub(b, a));
  if (vdot(n, a) >= 0.0f) return;
  const pv *sa = &cs[i0], *sb = &cs[i1], *sc = &cs[i2];
  if (off_screen(sa, sb, sc)) return;
  put_tri(a, b, c, sa, sb, sc, lit_cam(base, n, fade), kind);
}

/* the track's cells: drawn as their parts when one is nearer than near_r (across the ground), else far */
static bool cell_near(int c) {
  const pt_track *t = W.t;
  float x0 = (float)(t->gx0 + c % t->gw) * 40.0f, z0 = (float)(t->gz0 + c / t->gw) * 40.0f;
  float dx = C.pos.x < x0 ? x0 - C.pos.x : C.pos.x > x0 + 40.0f ? C.pos.x - x0 - 40.0f : 0.0f;
  float dz = C.pos.z < z0 ? z0 - C.pos.z : C.pos.z > z0 + 40.0f ? C.pos.z - z0 - 40.0f : 0.0f;
  return dx * dx + dz * dz < near_r * near_r;
}

typedef struct {
  uint16_t inst;
  uint8_t chunk, pad;
  float dist;
} vis_t;
static vis_t vis[MAX_VIS];
static int nvis;

static void collect(int i, const pt_inst *in, void *ctx) {
  (void)ctx;
  const pt_part *p = &pt_parts[in->part];
  const int8_t *o = world_orient(in);
  v3 o0 = world_origin(in);
  for (int k = 0; k < p->nchunk; k++) {
    const pt_chunk *ch = &pt_chunks[p->chunk + k];
    v3 lo = V3((float)ch->box[0], (float)ch->box[1], (float)ch->box[2]);
    v3 hi = V3((float)ch->box[3], (float)ch->box[4], (float)ch->box[5]);
    v3 lc = vmul(vadd(lo, hi), 0.5f / PT_FIX);
    float r = vlen(vsub(hi, lo)) * (0.5f / PT_FIX);
    v3 wc = vadd(V3((float)o[0] * lc.x + (float)o[1] * lc.y + (float)o[2] * lc.z,
                    (float)o[3] * lc.x + (float)o[4] * lc.y + (float)o[5] * lc.z,
                    (float)o[6] * lc.x + (float)o[7] * lc.y + (float)o[8] * lc.z), o0);
    v3 cc = to_cam(wc);
    if (!sphere_visible(cc, r)) continue;
    float d = vlen(vsub(wc, C.pos)) - r;
    vis_t *v;
    if (nvis < MAX_VIS) v = &vis[nvis++];
    else {
      /* (full: the nearest are kept, and the next frame draws the parts less far) */
      rd_dropped = 1;
      int far = 0;
      for (int j = 1; j < MAX_VIS; j++)
        if (vis[j].dist > vis[far].dist) far = j;
      if (vis[far].dist <= d) continue;
      v = &vis[far];
    }
    v->inst = (uint16_t)i, v->chunk = (uint8_t)k, v->dist = d;
  }
}

/* the kerbs: near the camera, a road edge (one colour in the parts' simplified pictures) cut into red and white
   stripes as PolyTrack's own models have them, 2 m each between odd metres of the part's x and z */
#define KERB_D 30.0f
typedef struct { v3 p; float l[2]; } kv;
static void kerb_emit(const kv *v, int n, const uint16_t col[2]) {
  float cx = 0.0f, cz = 0.0f;
  for (int i = 0; i < n; i++) cx += v[i].l[0], cz += v[i].l[1];
  cx /= (float)n, cz /= (float)n;
  int k = ((int)__builtin_floorf((cx + 1.0f) * 0.5f) + (int)__builtin_floorf((cz + 1.0f) * 0.5f)) & 1;
  for (int i = 1; i + 1 < n; i++) cam_tri(v[0].p, v[i].p, v[i + 1].p, col[k], RK_SOLID);
}
/* (the polygon v cut at the odd metres of axis a, each piece cut at those of the next axis, or kept) */
static void kerb_cut(const kv *v, int n, int a, const uint16_t col[2]) {
  if (a == 2) {
    kerb_emit(v, n, col);
    return;
  }
  float lo = v[0].l[a], hi = lo;
  for (int i = 1; i < n; i++) lo = pt_minf(lo, v[i].l[a]), hi = pt_maxf(hi, v[i].l[a]);
  kv cur[12], part[12];
  int m = n;
  memcpy(cur, v, sizeof(kv) * (size_t)n);
  for (float c = 2.0f * __builtin_ceilf((lo - 1.0f) * 0.5f) + 1.0f; c < hi && m >= 3; c += 2.0f) {
    if (c <= lo) continue;
    /* (below c: a piece; above: what is left) */
    kv rest[12];
    int np = 0, nr = 0;
    for (int i = 0; i < m && np < 11 && nr < 11; i++) {
      const kv *A = &cur[i], *B = &cur[(i + 1) % m];
      float da = A->l[a] - c, db = B->l[a] - c;
      if (da <= 0.0f) part[np++] = *A;
      if (da >= 0.0f) rest[nr++] = *A;
      if ((da < 0.0f && db > 0.0f) || (da > 0.0f && db < 0.0f)) {
        float t = da / (da - db);
        kv q = {vadd(A->p, vmul(vsub(B->p, A->p), t)), {A->l[0] + (B->l[0] - A->l[0]) * t, A->l[1] + (B->l[1] - A->l[1]) * t}};
        part[np++] = q, rest[nr++] = q;
      }
    }
    if (np >= 3) kerb_cut(part, np, a + 1, col);
    memcpy(cur, rest, sizeof(kv) * (size_t)nr);
    m = nr;
  }
  if (m >= 3) kerb_cut(cur, m, a + 1, col);
}
static void kerb(int i0, int i1, int i2, const float M[3][3], v3 t, int env, int fade) {
  v3 a = cv[i0], b = cv[i1], c = cv[i2];
  v3 n = vcross(vsub(c, a), vsub(b, a));
  if (vdot(n, a) >= 0.0f || off_screen(&cs[i0], &cs[i1], &cs[i2])) return;
  uint16_t col[2] = {lit_cam(matlin[env][PT_M_ROAD_EDGE_WHITE], n, fade), lit_cam(matlin[env][PT_M_ROAD_EDGE_RED], n, fade)};
  /* (the part's x and z of a point in the camera's space, in metres: M's columns are the part's axes, 1/256 m long) */
  kv v[3];
  const int idx[3] = {i0, i1, i2};
  for (int i = 0; i < 3; i++) {
    v3 d = vsub(cv[idx[i]], t);
    v[i].p = cv[idx[i]];
    v[i].l[0] = (M[0][0] * d.x + M[1][0] * d.y + M[2][0] * d.z) * (float)PT_FIX;
    v[i].l[1] = (M[0][2] * d.x + M[1][2] * d.y + M[2][2] * d.z) * (float)PT_FIX;
  }
  kerb_cut(v, 3, 0, col);
}

static void draw_chunk(const vis_t *v) {
  pt_inst inst;
  world_inst(v->inst, &inst);
  const pt_inst *in = &inst;
  const pt_part *p = &pt_parts[in->part];
  const pt_chunk *ch = &pt_chunks[p->chunk + v->chunk];
  if (!ch->ntri) return;
  const int8_t *o = world_orient(in);
  /* part space (1/256 m) -> camera space */
  float M[3][3];
  v3 ax[3] = {C.right, C.up, C.fwd};
  for (int i = 0; i < 3; i++) {
    float a[3] = {ax[i].x, ax[i].y, ax[i].z};
    for (int j = 0; j < 3; j++)
      M[i][j] = (a[0] * (float)o[j] + a[1] * (float)o[3 + j] + a[2] * (float)o[6 + j]) * (1.0f / PT_FIX);
  }
  v3 t = to_cam(world_origin(in));
  const uint8_t *cb = pt_blob + ch->off;
  const int ib = p->ib;
  for (int k = 0; k < ch->nv; k++) {
    int32_t q[3];
    pt_vertex(p, pt_bits(cb, (uint32_t)(k * ib), ib), q);
    vert(k, (float)q[0], (float)q[1], (float)q[2], M, t);
  }
  /* the colours: the track's world, or the one the part asks for */
  int env = env_now;
  int col = in->color;
  if (col >= 1 && col <= 3) env = col - 1;
  const float *custom = (p->custom && col >= 32 && col <= 40) ? custom_lin[col - 32] : NULL;
  uint32_t mask = p->simple ? pt_masks[W.t->mask + in->mask] : 0xFFFFFFFFu;
  int fade = fog_at(v->dist);
  bool kerbs = v->dist < KERB_D;
  pt_reader rd = {cb, (uint32_t)(ch->nv * ib)};
  int next = 0, m = 0;
  const float *base = matlin[env][0];
  for (int k = 0; k < ch->ntri; k++) {
    int i0 = pt_vnum(&rd, &next, PT_KREN), i1 = pt_vnum(&rd, &next, PT_KREN), i2 = pt_vnum(&rd, &next, PT_KREN);
    if (!pt_get(&rd, 1)) {
      m = (int)pt_get(&rd, 5);
      base = (custom && m == PT_M_BLOCK_SURFACE) ? custom : matlin[env][m];
    }
    if (k < 32 && !(mask & (1u << k))) continue;
    if (m == PT_M_ROAD_EDGE && kerbs) kerb(i0, i1, i2, M, t, env, fade);
    else face(i0, i1, i2, base, fade, RK_SOLID);
  }
}

/* a piece of the far picture (data.h: pt_track.far, tools/shrink.py: far_encode) at d: its head read, then drawn
   unless its cell is near or it is out of sight; the next piece */
static const uint8_t *far_piece(const uint8_t *h) {
  uint32_t len = pt_bits(h, 0, 12), ntri = pt_bits(h, 12, 10), nv = pt_bits(h, 22, 8) + 1, cell = pt_bits(h, 30, 8);
  if (cell_near((int)cell) || (rd_only_cell && (int)cell != rd_only_cell - 1)) return h + len;
  int32_t lo[3];
  for (int a = 0; a < 3; a++) lo[a] = (int32_t)(pt_bits(h, 38 + 14 * (uint32_t)a, 14) << 18) >> 18;
  const float s = 1.0f / PT_FAR_Q;
  v3 l = V3((float)lo[0] * s, (float)lo[1] * s, (float)lo[2] * s);
  v3 e = V3((float)pt_bits(h, 80, 8), (float)pt_bits(h, 88, 8), (float)pt_bits(h, 96, 8));
  v3 wc = vadd(l, vmul(e, 0.5f));
  float r = vlen(e) * 0.5f;
  v3 cc = to_cam(wc);
  if (!sphere_visible(cc, r)) return h + len;
  rd_far++;
  float d = vlen(vsub(wc, C.pos)) - r;
  int fade = fog_at(d);
  float M[3][3];
  v3 ax[3] = {C.right, C.up, C.fwd};
  for (int i = 0; i < 3; i++) M[i][0] = ax[i].x * s, M[i][1] = ax[i].y * s, M[i][2] = ax[i].z * s;
  v3 t = to_cam(l);
  const uint16_t *fk = pt_farkey + W.t->fkey;
  pt_reader rd = {h + 13, 0};
  static int16_t qv[256][3];
  int next = 0;
  const float *base = matlin[env_now][0];
  int kb = W.t->fkb;
  for (uint32_t k = 0; k < ntri; k++) {
    int iv[3];
    for (int j = 0; j < 3; j++) {
      if (!pt_get(&rd, 1)) {
        iv[j] = pt_vback(&rd, next, PT_KREN);
        continue;
      }
      /* a new vertex: from the ones before it in the triangle, then the last new one (far_vertex) */
      if (next >= (int)nv) return h + len;   /* (never: the head counts them) */
      const int16_t *r0 = j ? qv[iv[0]] : next ? qv[next - 1] : NULL;
      const int16_t *r1 = j > 1 ? qv[iv[1]] : j == 1 && next ? qv[next - 1] : NULL;
      int16_t *v = qv[next];
      for (int a = 0; a < 3; a++) {
        int b0 = r0 ? r0[a] : 0;
        if (pt_get(&rd, 1)) v[a] = (int16_t)b0;
        else if (pt_get(&rd, 1)) v[a] = (int16_t)(r1 ? r1[a] : 0);
        else {
          int n = __builtin_ctz(pt_bits(rd.p, rd.bit, 16) | 0x10000u);
          rd.bit += (uint32_t)n + 1;
          uint32_t mm = (1u << n) | pt_get(&rd, n);
          uint32_t z = ((mm - 1u) << PT_FAR_KV) | pt_get(&rd, PT_FAR_KV);
          v[a] = (int16_t)(b0 + ((z & 1) ? -(int)((z + 1) >> 1) : (int)(z >> 1)));
        }
      }
      vert(next, (float)v[0], (float)v[1], (float)v[2], M, t);
      iv[j] = next++;
    }
    if (!pt_get(&rd, 1)) {
      uint32_t key = fk[pt_get(&rd, kb)];
      int m = (int)(key & 31), col = (int)(key >> 8), env = col >= 1 && col <= 3 ? col - 1 : env_now;
      base = col >= 32 ? custom_lin[col - 32] : matlin[env][m];
    }
    face(iv[0], iv[1], iv[2], base, fade, RK_FAR);
  }
  return h + len;
}

/* the mountains: a ring round the track (main.bundle.js, createMountainVertices), drawn behind everything, the outer
   rings first */
static void mountains(void) {
  int s = W.mseg;
  if (!s) return;
  /* (at the lowest qualities: every other segment, the nearer rings) */
  int de = qcur <= 1 ? 2 : 1, k0 = qcur <= 1 ? 3 : 6;
  int ns = s / de;
  /* each ring's points on the screen, two rings at a time */
  pv *ring[2] = {(pv *)pt_scratch, (pv *)pt_scratch + 160};
  _Static_assert(sizeof(pv) * 320 <= sizeof pt_scratch, "pt_scratch");
  v3 c0 = to_cam(V3(W.mx, 0.0f, W.mz));
  v3 X = V3(C.right.x, C.up.x, C.fwd.x), Y = V3(C.right.y, C.up.y, C.fwd.y), Z = V3(C.right.z, C.up.z, C.fwd.z);
  float da = 2.0f * PT_PI * (float)de / (float)s, cd = pt_cosf(da), sd = pt_sinf(da);
  for (int k = k0 + 1; k >= 0; k--) {
    pv *o = ring[k & 1];
    float rad = W.mr + 100.0f * (float)k, ca = 1.0f, sa = 0.0f;
    for (int e = 0; e < ns; e++) {
      float h = (float)W.mh[e * de][k] * (100.0f / 255.0f);
      project_pv(vadd(c0, vadd(vmul(X, ca * rad), vadd(vmul(Z, sa * rad), vmul(Y, h)))), &o[e]);
      float c2 = ca * cd - sa * sd;
      sa = sa * cd + ca * sd, ca = c2;
    }
    if (k > k0) continue;
    const pv *in = ring[k & 1], *out = ring[(k + 1) & 1];
    float r0 = rad, r1 = rad + 100.0f, ca0 = 1.0f, sa0 = 0.0f;
    for (int e = 0; e < ns; e++) {
      int e1 = (e + 1) % ns;
      float ca1 = ca0 * cd - sa0 * sd, sa1 = sa0 * cd + ca0 * sd;
      float h00 = (float)W.mh[e * de][k], h10 = (float)W.mh[e1 * de][k];
      float h01 = (float)W.mh[e * de][k + 1], h11 = (float)W.mh[e1 * de][k + 1];
      const pv *A = &in[e], *B = &in[e1], *Cc = &out[e1], *D = &out[e];
      float cA = ca0, sA = sa0;
      ca0 = ca1, sa0 = sa1;
      if (h00 + h10 + h01 + h11 == 0.0f) continue;
      int all = A->code & B->code & Cc->code & D->code, any = A->code | B->code | Cc->code | D->code;
      if ((all & (PV_NEAR | PV_L | PV_R | PV_T | PV_B))) continue;
      /* the corners in the world (from the ring's centre), for the light */
      const float hs = 100.0f / 255.0f;
      v3 wa = V3(cA * r0, h00 * hs, sA * r0), wb = V3(ca1 * r0, h10 * hs, sa1 * r0);
      v3 wc = V3(ca1 * r1, h11 * hs, sa1 * r1), wd = V3(cA * r1, h01 * hs, sA * r1);
      v3 n1 = vnorm(vcross(vsub(wb, wa), vsub(wc, wa))), n2 = vnorm(vcross(vsub(wc, wa), vsub(wd, wa)));
      uint16_t col1 = lit(ground_lin[env_now], n1.y, vdot(n1, sun), 0);
      uint16_t col2 = lit(ground_lin[env_now], n2.y, vdot(n2, sun), 0);
      if (!(any & (PV_NEAR | PV_GUARD))) {
        store_pv(A, B, Cc, col1, RK_BACK);
        store_pv(A, Cc, D, col2, RK_BACK);
      } else {
        v3 m0 = V3(W.mx, 0.0f, W.mz);
        v3 qa = to_cam(vadd(m0, wa)), qb = to_cam(vadd(m0, wb)), qc = to_cam(vadd(m0, wc)), qd = to_cam(vadd(m0, wd));
        cam_tri(qa, qb, qc, col1, RK_BACK);
        cam_tri(qa, qc, qd, col2, RK_BACK);
      }
    }
  }
}

void rd_track(void) {
  /* the mountains, kept at the back */
  to_back = true;
  nmount0 = nback;
  mountains();
  nmount1 = nback;
  rd_mtris = nmount1 - nmount0;
  to_back = false;
  /* the near cells' parts, nearest first, so that when there is no more room it is the far ones that go */
  const pt_track *t = W.t;
  nvis = 0;
  for (int c = 0; c < t->gw * t->gh; c++)
    if (cell_near(c) && (!rd_only_cell || c == rd_only_cell - 1)) world_cell(c, collect, NULL);
  for (int i = 1; i < nvis; i++) {
    vis_t v = vis[i];
    int j = i - 1;
    while (j >= 0 && vis[j].dist > v.dist) vis[j + 1] = vis[j], j--;
    vis[j + 1] = v;
  }
  wk = NEAR, wbase = ZNEAR, wspan = ZSPAN;
  for (int i = 0; i < nvis; i++) draw_chunk(&vis[i]);
  rd_chunks = nvis;
  /* the far picture, in the depths' lower half */
  wk = FAR_K, wbase = 0.0f, wspan = 32767.0f;
  const uint8_t *h = pt_blob + t->far;
  rd_far = 0;
  for (int i = 0; i < t->nfar; i++) h = far_piece(h);
  wk = NEAR, wbase = ZNEAR, wspan = ZSPAN;
  to_back = true;
}

/* ------------------------------------------------------------------ the car */
car_look car_look_of(const car_t *c) {
  car_look l;
  memset(&l, 0, sizeof l);
  l.pos = c->pos, l.rot = c->rot;
  for (int i = 0; i < 4; i++) l.susp[i] = c->w[i].susp, l.spin[i] = c->w[i].rotation;
  l.steer = c->w[0].steering;
  l.brake = c->brake_light;
  return l;
}

car_look car_look_mix(const car_look *a, const car_look *b, float t) {
  car_look l = *b;
  l.pos = vadd(a->pos, vmul(vsub(b->pos, a->pos), t));
  qt q0 = a->rot, q1 = b->rot;
  if (q0.x * q1.x + q0.y * q1.y + q0.z * q1.z + q0.w * q1.w < 0.0f) q1.x = -q1.x, q1.y = -q1.y, q1.z = -q1.z, q1.w = -q1.w;
  qt q = {q0.x + (q1.x - q0.x) * t, q0.y + (q1.y - q0.y) * t, q0.z + (q1.z - q0.z) * t, q0.w + (q1.w - q0.w) * t};
  l.rot = qnorm(q);
  for (int i = 0; i < 4; i++) l.susp[i] = a->susp[i] + (b->susp[i] - a->susp[i]) * t;
  return l;
}

static void car_mesh(const int16_t *vtx, int nv, const uint8_t *tr, int nt, const float M[3][3], v3 t,
                     const float mat[7][3], const car_look *c) {
  for (int k = 0; k < nv; k++) vert(k, (float)vtx[k * 3], (float)vtx[k * 3 + 1], (float)vtx[k * 3 + 2], M, t);
  int kind = c->ghost ? RK_GHOST : RK_SOLID;
  for (int k = 0; k < nt; k++, tr += 4) {
    v3 a = cv[tr[0]], b = cv[tr[1]], cc = cv[tr[2]];
    v3 n = vcross(vsub(b, a), vsub(cc, a));
    if (vdot(n, a) >= 0.0f) continue;
    const pv *sa = &cs[tr[0]], *sb = &cs[tr[1]], *sc = &cs[tr[2]];
    if (off_screen(sa, sb, sc)) continue;
    int m = tr[3];
    uint16_t col = m == PT_CM_BRAKELIGHT && c->brake ? rgb565(255, 102, 77) : lit_cam(mat[m], n, 0);
    put_tri(a, b, cc, sa, sb, sc, col, kind);
  }
}

static void mat_mul(float M[3][3], const m3 *rot) {
  v3 ax[3] = {C.right, C.up, C.fwd};
  for (int i = 0; i < 3; i++)
    for (int j = 0; j < 3; j++) {
      v3 col = mcolumn(rot, j);
      M[i][j] = vdot(ax[i], col) * (1.0f / PT_FIX);
    }
}

void rd_car(const car_look *c) {
  float mat[7][3];
  hex_lin(rd_paints[c->paint & 7], mat[PT_CM_MAIN]);
  hex_lin(0xFFFFFF, mat[PT_CM_STRIPE]);
  for (int i = 2; i < 7; i++)
    for (int k = 0; k < 3; k++) mat[i][k] = (float)pt_carmat[(i - 2) * 3 + k] / 4096.0f;
  hex_lin(0x131313, mat[PT_CM_METAL]);
  hex_lin(0x666666, mat[PT_CM_RIM]);
  if (c->ghost) {
    for (int i = 0; i < 7; i++)
      for (int k = 0; k < 3; k++) mat[i][k] = mat[i][k] * 0.4f + 0.35f;
  }
  m3 R;
  qmat(c->rot, &R);
  float M[3][3];
  mat_mul(M, &R);
  /* the body and the suspension: the model drawn at the body's transform, moved up by the mass offset */
  v3 t = to_cam(vadd(c->pos, mrow(&R, V3(0.0f, CAR_MASS_OFFSET, 0.0f))));
  if (t.z < -6.0f || t.z > 400.0f) return;
  wk = NEAR, wbase = ZNEAR, wspan = ZSPAN;
  car_mesh(pt_body_v, PT_BODY_NV, pt_body_t, PT_BODY_NT, M, t, mat, c);
  if (!c->ghost && t.z < 60.0f) car_mesh(pt_extra_v, PT_EXTRA_NV, pt_extra_t, PT_EXTRA_NT, M, t, mat, c);
  /* the wheels: at their suspension's end, turned by the steering (front) and rolling */
  for (int i = 0; i < 4; i++) {
    v3 wp = vadd(c->pos, mrow(&R, vadd(car_wheel_pos[i], V3(0.0f, -c->susp[i], 0.0f))));
    float st = i < 2 ? c->steer : 0.0f;
    qt qs = {0.0f, pt_sinf(st * 0.5f), 0.0f, pt_cosf(st * 0.5f)};
    qt qr = {pt_sinf(c->spin[i] * 0.5f), 0.0f, 0.0f, pt_cosf(c->spin[i] * 0.5f)};
    m3 WR;
    qmat(qmul(qmul(c->rot, qs), qr), &WR);
    float WM[3][3];
    mat_mul(WM, &WR);
    car_mesh(pt_wheel_v, PT_WHEEL_NV, pt_wheel_t, PT_WHEEL_NT, WM, to_cam(wp), mat, c);
  }
}

/* the car's shadow: its outline cast along the sun onto the ground under its wheels */
void rd_shadow(const car_look *c, const car_t *phys) {
  v3 n = V3(0.0f, 0.0f, 0.0f), p = n;
  int k = 0;
  for (int i = 0; i < 4; i++)
    if (phys->w[i].contact) n = vadd(n, phys->w[i].normal), p = vadd(p, phys->w[i].point), k++;
  if (!k) {
    if (!phys->ground_on) return;
    n = V3(0.0f, 1.0f, 0.0f);
    p = V3(c->pos.x, 0.0f, c->pos.z);
  } else {
    n = vnorm(n), p = vmul(p, 1.0f / (float)k);
  }
  m3 R;
  qmat(c->rot, &R);
  static const float FOOT[6][2] = {{0.75f, 1.6f}, {0.55f, 1.9f}, {-0.55f, 1.9f}, {-0.75f, 1.6f}, {-0.75f, -1.9f}, {0.75f, -1.9f}};
  v3 q[6];
  float dn = vdot(sun, n);
  if (dn < 0.2f) return;
  for (int i = 0; i < 6; i++) {
    v3 w = vadd(c->pos, mrow(&R, V3(FOOT[i][0], CAR_MASS_OFFSET - 0.2f, FOOT[i][1])));
    /* along the sun onto the plane through p */
    float d = vdot(vsub(w, p), n);
    if (d < -0.5f) return;
    v3 s = vsub(w, vmul(sun, d / dn));
    q[i] = to_cam(vadd(s, vmul(n, 0.02f)));
  }
  wk = NEAR, wbase = ZNEAR, wspan = ZSPAN;
  for (int i = 1; i + 1 < 6; i++) cam_tri(q[0], q[i], q[i + 1], 0, RK_SHADOW);
}

/* the picture's quality follows the time a frame's work takes (the physics and the picture): down at once when
   slow (or out of room for triangles), up slowly. rd_ease_for: a frame whose physics took long is drawn simpler */
void rd_ease_for(uint32_t physics_ms) { rd_ease = physics_ms > 10 ? 2 : physics_ms > 6 ? 1 : 0; }
#ifndef UP_AT
#define UP_AT 22
#endif
void rd_adapt(uint32_t spent_ms) {
  static uint32_t quick;
  int q = rd_detail;
  /* (a frame near 33 ms: down at once, two steps when past it) */
  if (spent_ms > 30 || rd_dropped) q -= spent_ms > 36 ? 2 : 1, quick = 0;
  else if (spent_ms < UP_AT) quick++;
  else quick = 0;
  if (q < 0) q = 0;
  if (quick >= 20 && q < RD_LEVELS - 1) q++, quick = 0;
  rd_detail = q;
}

/* ------------------------------------------------------------------ drawing a strip */
static uint16_t zbuf[SCREEN_W * STRIP_ROWS] __attribute__((aligned(4)));


/* back_lut for this frame: the sky dome (horizon white, zenith (5, 140, 255)) above, the lit ground below, fading
   into the haze (#9bd1ff) with distance; each colour in quarters of its 8 bits, then each channel's steps of RGB565
   cut in four, the pixels of a 2 x 2 taking the next step up from the first, third, fourth and second quarter on */
_Static_assert(sizeof(uint32_t) * 2 * 256 <= sizeof pt_scratch, "pt_scratch");
static void back_build(void) {
  float hz[3], *g = back_g;
  hex_lin(0x9BD1FF, hz);
  for (int i = 0; i < 256; i++) {
    float dy = ((float)i - 127.5f) / 127.5f;
    int c[3];
    if (dy >= 0.0f) {
      float h = pt_powf(pt_clampf(dy, 0.01f, 1.0f), 0.2f);
      c[0] = (int)((5.0f * h + 255.0f * (1.0f - h)) * 4.0f + 0.5f);
      c[1] = (int)((140.0f * h + 255.0f * (1.0f - h)) * 4.0f + 0.5f);
      c[2] = 1020;
    } else {
      float dist = pt_maxf(C.pos.y, 0.25f) / -dy;
      float t = pt_clampf(dist / 10000.0f, 0.0f, 1.0f);
      for (int k = 0; k < 3; k++) {
        /* (between two of srgb's steps: a quarter for each quarter of the way) */
        float l = (g[k] + (hz[k] - g[k]) * t) * 1024.0f;
        int j = (int)l;
        j = j < 0 ? 0 : j > 1023 ? 1023 : j;
        float f = pt_clampf(l - (float)j, 0.0f, 1.0f);
        c[k] = srgb[j] * 4 + (int)((float)(srgb[j + 1] - srgb[j]) * 4.0f * f);
      }
    }
    /* (in quarters of a step of 5 or 6 bits) */
    int r = c[0] * 124 / 1020, gg = c[1] * 252 / 1020, b = c[2] * 124 / 1020;
    static const uint8_t D[4] = {0, 2, 3, 1};
    uint32_t px[4];
    for (int k = 0; k < 4; k++) {
      int d = D[k], r5 = (r + d) >> 2, g6 = (gg + d) >> 2, b5 = (b + d) >> 2;
      px[k] = (uint32_t)((r5 > 31 ? 31 : r5) << 11 | (g6 > 63 ? 63 : g6) << 5 | (b5 > 31 ? 31 : b5));
    }
    back_lut[0][i] = px[0] | px[1] << 16;
    back_lut[1][i] = px[2] | px[3] << 16;
  }
}

__attribute__((noinline)) static void background(int ys, int ye) {
  /* the view ray's height, every 32 pixels (in between, a straight line, a colour every 8 pixels): dir = right (x - CX)/f
     + up (CY - y)/f + fwd; and the depth buffer cleared */
  float rx = C.right.y / focal, uy = C.up.y / focal, fy = C.fwd.y, ff = 1.0f / (focal * focal);
  uint32_t *zall = (uint32_t *)zbuf;
  for (int x = 0; x < (ye - ys) * SCREEN_W / 2; x += 8)
    zall[x] = zall[x + 1] = zall[x + 2] = zall[x + 3] = zall[x + 4] = zall[x + 5] = zall[x + 6] = zall[x + 7] = 0;
  for (int y = ys; y < ye; y++) {
    uint32_t *row = (uint32_t *)(void *)(gfx_buf + (y - ys) * SCREEN_W);
    const uint32_t *lut = back_lut[y & 1];
    float yy = CY - ((float)y + 0.5f);
    float base = uy * yy + fy, yy2 = yy * yy * ff + 1.0f;
    int32_t prev = 0;
    for (int x = 0; x <= SCREEN_W; x += 32) {
      float xx = (float)x - CX;
      float n = (rx * xx + base) / pt_sqrtf(xx * xx * ff + yy2);
      int32_t idx = (int32_t)((n * 127.5f + 127.5f) * 65536.0f);
      idx = idx < 0 ? 0 : idx > 0xFFFFFF ? 0xFFFFFF : idx;
      if (x > 0) {
        uint32_t *o = row + (x - 32) / 2;
        if ((prev >> 16) == (idx >> 16)) {
          uint32_t c = lut[prev >> 16];
          for (int k = 0; k < 16; k += 4) o[k] = o[k + 1] = o[k + 2] = o[k + 3] = c;
        } else {
          int32_t d = (idx - prev) / 4, f = prev + d / 2;
          for (int k = 0; k < 16; k += 4, f += d) {
            uint32_t c = lut[f >> 16];
            o[k] = o[k + 1] = o[k + 2] = o[k + 3] = c;
          }
        }
      }
      prev = idx;
    }
  }
}



/* (the fast rows' depths: 3.29, the 16 bits kept from bit QS) */
#define QS 13

/* a triangle's rows nr from prow (its depths at zrow), its edges xa, xb (16.16 pixels) going by sa, sb a row */
typedef struct { int32_t xa, sa, xb, sb; } edge2;

/* rows painted, no depth (the mountains) */
__attribute__((noinline)) static void rows_back(const edge2 *e, int nr, uint16_t *prow, uint16_t col) {
  int32_t xa = e->xa, xb = e->xb;
  uint32_t cc = col * 0x10001u;
  for (; nr > 0; nr--, xa += e->sa, xb += e->sb, prow += SCREEN_W) {
    int pa = xa >> 16, pb = xb >> 16;
    if (pa < 0) pa = 0;
    if (pb > SCREEN_W) pb = SCREEN_W;
    if (pb <= pa) continue;
    uint16_t *p = prow + pa;
    int n = pb - pa;
    if (pa & 1) *p++ = col, n--;
    uint32_t *pw = (uint32_t *)(void *)p;
    for (int k = n >> 1; k > 0; k--) *pw++ = cc;
    if (n & 1) *(uint16_t *)pw = col;
  }
}

/* rows where nearer than what is there (the track and the cars), of a triangle whose depths need no keeping in range:
   q = qr + bq x (3.29, wrapping: right at the pixels drawn), qr going by cq a row */
__attribute__((noinline)) static void rows_z(const edge2 *e, int nr, uint32_t qr, uint32_t cq, uint32_t bq,
                                             uint16_t *prow, uint16_t *zrow, uint16_t col) {
#ifdef SIMD
  /* (by hand: two pixels a word, each half nearer than what is there taking the depth and the colour. In P what does
     not stay in a register: sa, sb, qr, cq, bq, prow, rows left, the row's end) */
  uint32_t P[8] = {(uint32_t)e->sa, (uint32_t)e->sb, qr, cq, bq, (uint32_t)prow, (uint32_t)nr, 0};
  register uint32_t *rp __asm__("r0") = P;
  register int32_t rxa __asm__("r1") = e->xa, rxb __asm__("r2") = e->xb;
  register uint32_t rbq3 __asm__("r4") = bq << 3, rd2 __asm__("r5") = bq * 2;
  register int32_t rzoff __asm__("r8") = (int32_t)((uintptr_t)zrow - (uintptr_t)prow);
  register uint32_t rcc __asm__("r9") = col * 0x10001u;
  __asm__ volatile(
      "1:\n\t"
      "asr     r11, r1, #16\n\t"           /* pa (the edges carry half a pixel) */
      "bic     r11, r11, r11, asr #31\n\t"
      "asr     r12, r2, #16\n\t"           /* pb */
      "cmp     r12, #320\n\t"
      "it      gt\n\t"
      "movgt   r12, #320\n\t"
      "cmp     r12, r11\n\t"
      "ble     8f\n\t"
      "ldr     lr, [r0, #16]\n\t"          /* q = qr + bq pa */
      "ldr     r3, [r0, #8]\n\t"
      "mla     r3, lr, r11, r3\n\t"
      "ldr     r6, [r0, #20]\n\t"
      "add     r10, r6, r12, lsl #1\n\t"   /* the row's end */
      "add     r6, r6, r11, lsl #1\n\t"
      "str     r10, [r0, #28]\n\t"
      "tst     r6, #2\n\t"
      "beq     2f\n\t"
      "ldrh    r11, [r6, r8]\n\t"          /* (a first pixel on its own) */
      "lsr     r12, r3, #13\n\t"
      "cmp     r12, r11\n\t"
      "itt     hi\n\t"
      "strhhi  r12, [r6, r8]\n\t"
      "strhhi  r9, [r6]\n\t"
      "add     r6, r6, #2\n\t"
      "add     r3, r3, lr\n\t"
      "2:\n\t"
      "bic     lr, r10, #3\n\t"            /* the whole words' end */
      "sub     r10, lr, r6\n\t"
      "tst     r10, #4\n\t"                /* (an odd number of words: one first) */
      "beq     5f\n\t"
      "ldr     r11, [r6, r8]\n\t"          /* the depths there */
      "add     r12, r4, r3, lsl #3\n\t"    /* (q + bq) << 3 */
      "pkhtb   r12, r12, r3, asr #13\n\t"  /* the two new ones */
      "usub16  r10, r11, r12\n\t"
      "sel     r11, r11, r12\n\t"
      "str     r11, [r6, r8]\n\t"
      "ldr     r11, [r6]\n\t"
      "sel     r11, r11, r9\n\t"
      "str     r11, [r6], #4\n\t"
      "add     r3, r3, r5\n\t"
      "5:\n\t"
      "cmp     r6, lr\n\t"
      "bhs     4f\n\t"
      "3:\n\t"
      "ldr     r11, [r6, r8]\n\t"
      "add     r12, r4, r3, lsl #3\n\t"
      "pkhtb   r12, r12, r3, asr #13\n\t"
      "usub16  r10, r11, r12\n\t"
      "sel     r11, r11, r12\n\t"
      "str     r11, [r6, r8]\n\t"
      "ldr     r11, [r6]\n\t"
      "sel     r11, r11, r9\n\t"
      "str     r11, [r6], #4\n\t"
      "add     r3, r3, r5\n\t"
      "ldr     r11, [r6, r8]\n\t"
      "add     r12, r4, r3, lsl #3\n\t"
      "pkhtb   r12, r12, r3, asr #13\n\t"
      "usub16  r10, r11, r12\n\t"
      "sel     r11, r11, r12\n\t"
      "str     r11, [r6, r8]\n\t"
      "ldr     r11, [r6]\n\t"
      "sel     r11, r11, r9\n\t"
      "str     r11, [r6], #4\n\t"
      "add     r3, r3, r5\n\t"
      "cmp     r6, lr\n\t"
      "blo     3b\n\t"
      "4:\n\t"
      "ldr     r10, [r0, #28]\n\t"         /* (a last pixel on its own) */
      "cmp     r6, r10\n\t"
      "bhs     8f\n\t"
      "ldrh    r11, [r6, r8]\n\t"
      "lsr     r12, r3, #13\n\t"
      "cmp     r12, r11\n\t"
      "itt     hi\n\t"
      "strhhi  r12, [r6, r8]\n\t"
      "strhhi  r9, [r6]\n\t"
      "8:\n\t"
      "ldr     r11, [r0, #0]\n\t"          /* the next row */
      "ldr     r12, [r0, #4]\n\t"
      "add     r1, r1, r11\n\t"
      "add     r2, r2, r12\n\t"
      "ldr     r11, [r0, #8]\n\t"
      "ldr     r12, [r0, #12]\n\t"
      "add     r11, r11, r12\n\t"
      "str     r11, [r0, #8]\n\t"
      "ldr     r11, [r0, #20]\n\t"
      "add     r11, r11, #640\n\t"
      "str     r11, [r0, #20]\n\t"
      "ldr     r11, [r0, #24]\n\t"
      "subs    r11, r11, #1\n\t"
      "str     r11, [r0, #24]\n\t"
      "bne     1b\n\t"
      : "+r"(rxa), "+r"(rxb)
      : "r"(rp), "r"(rbq3), "r"(rd2), "r"(rzoff), "r"(rcc)
      : "r3", "r6", "r10", "r11", "r12", "lr", "cc", "memory");
#else
  int32_t xa = e->xa, xb = e->xb;
  for (; nr > 0; nr--, xa += e->sa, xb += e->sb, qr += cq, prow += SCREEN_W, zrow += SCREEN_W) {
    int pa = xa >> 16, pb = xb >> 16;
    if (pa < 0) pa = 0;
    if (pb > SCREEN_W) pb = SCREEN_W;
    int n = pb - pa;
    if (n <= 0) continue;
    uint32_t q = qr + bq * (uint32_t)pa;
    uint16_t *p = prow + pa, *z = zrow + pa;
    for (int x = 0; x < n; x++, q += bq) {
      uint32_t v = q >> QS;
      if (v > z[x]) z[x] = (uint16_t)v, p[x] = col;
    }
  }
#endif
}

/* rows of any kind, the depths kept in range at each row (slivers, triangles at the near plane or the far end): w =
   wr + B x, wr going by C a row; dq: B as 2.30 */
__attribute__((noinline)) static void rows_any(const edge2 *e, int nr, int r, int kind, float wr, float B, float C,
                                               uint16_t *prow, uint16_t *zrow, uint16_t col) {
  int32_t xa = e->xa, xb = e->xb, dq = (int32_t)(pt_clampf(B, -1.9f, 1.9f) * 1073741824.0f);
  for (; nr > 0; nr--, r++, xa += e->sa, xb += e->sb, wr += C, prow += SCREEN_W, zrow += SCREEN_W) {
    int pa = xa >> 16, pb = xb >> 16;
    if (pa < 0) pa = 0;
    if (pb > SCREEN_W) pb = SCREEN_W;
    if (pb <= pa) continue;
    int n = pb - pa;
    uint16_t *p = prow + pa, *z = zrow + pa;
    float wa = wr + B * (float)pa;
    if (wa < 0.0f) wa = 0.0f;
    if (wa > 0.99998f) wa = 0.99998f;
    int32_t qa = (int32_t)(wa * 1073741824.0f), d = dq;
    int32_t qe = qa + d * (n - 1);
    if (n > 1 && (qe < 0 || qe > 1073725440)) d = ((qe < 0 ? 0 : 1073725440) - qa) / (n - 1);
    if (kind == RK_GHOST) {
      for (int x = (pa + r) & 1; x < n; x += 2) {
        uint32_t q = (uint32_t)(qa + d * x) >> 14;
        if (q > z[x]) p[x] = col;
      }
    } else if (kind == RK_SHADOW) {
      for (int x = 0; x < n; x++, qa += d) {
        uint32_t q = (uint32_t)qa >> 14;
        if (q + 12 >= z[x]) {
          uint16_t c = p[x];
          /* 60 % of the sun taken away: about five eighths of the colour */
          p[x] = (uint16_t)(((c >> 1) & 0x7BEF) + ((c >> 3) & 0x18E3));
        }
      }
    } else {
      for (int x = 0; x < n; x++, qa += d) {
        uint32_t q = (uint32_t)qa >> 14;
        if (q > z[x]) z[x] = (uint16_t)q, p[x] = col;
      }
    }
  }
}

__attribute__((noinline)) static void raster(const tri *t, int ys, int ye) {
  int Y0 = t->y[0], Y2 = t->y[2];
  int ta = (Y0 + 7) >> 4, tb = (Y2 + 7) >> 4;
  int ra = ta > ys ? ta : ys, rb = tb < ye ? tb : ye;
  if (ra >= rb) return;
  /* (in 1/16 pixel) */
  float x0 = (float)t->x[0], y0 = (float)Y0, x1 = (float)t->x[1], y1 = (float)t->y[1], x2 = (float)t->x[2], y2 = (float)Y2;
  float dx1 = x1 - x0, dy1 = y1 - y0, dx2 = x2 - x0, dy2 = y2 - y0;
  float det = dx1 * dy2 - dx2 * dy1;
  if (det > -2.56f && det < 2.56f) return;
  int kind = t->kind;
  uint16_t col = t->c;
  /* the edges, in 16.16 pixels a row (and half a pixel on: a pixel's column is then their whole part): the long one
     (0 to 2), the short ones (0 to 1 above the middle corner's row rm, 1 to 2 from it), on the left when the middle
     corner is (det < 0) */
  float yc = (float)(ra * 16 + 8);
  float s02 = dx2 / dy2;
  int32_t XL = (int32_t)((x0 + (yc - y0) * s02) * 4096.0f) + 0x7FFF, SL = (int32_t)(s02 * 65536.0f);
  int rm = (t->y[1] + 7) >> 4;
  rm = rm < ra ? ra : rm > rb ? rb : rm;
  edge2 e[2];
  bool mleft = det < 0.0f;
  if (rm > ra) {
    /* (y1 > y0 then: and when less than a row apart, one row and no step) */
    float ss = dx1 / dy1;
    int32_t XS = (int32_t)((x0 + (yc - y0) * ss) * 4096.0f) + 0x7FFF, SS = (int32_t)(pt_clampf(ss, -16384.0f, 16384.0f) * 65536.0f);
    if (mleft) e[0].xa = XS, e[0].sa = SS, e[0].xb = XL, e[0].sb = SL;
    else e[0].xa = XL, e[0].sa = SL, e[0].xb = XS, e[0].sb = SS;
  }
  if (rb > rm) {
    float ss = (x2 - x1) / (y2 - y1), ycm = (float)(rm * 16 + 8);
    int32_t XS = (int32_t)((x1 + (ycm - y1) * ss) * 4096.0f) + 0x7FFF, SS = (int32_t)(pt_clampf(ss, -16384.0f, 16384.0f) * 65536.0f);
    int32_t XLm = XL + SL * (rm - ra);
    if (mleft) e[1].xa = XS, e[1].sa = SS, e[1].xb = XLm, e[1].sb = SL;
    else e[1].xa = XLm, e[1].sa = SL, e[1].xb = XS, e[1].sb = SS;
  }
  uint16_t *prow = gfx_buf + (ra - ys) * SCREEN_W, *zrow = zbuf + (ra - ys) * SCREEN_W;
  if (kind == RK_BACK) {
    if (rm > ra) rows_back(&e[0], rm - ra, prow, col);
    if (rb > rm) rows_back(&e[1], rb - rm, prow + (rm - ra) * SCREEN_W, col);
    return;
  }
  /* the depth: w = wr + B x along a row (x in pixels), wr going by C a row */
  int iw0 = t->w[0], iw1 = t->w[1], iw2 = t->w[2];
  float w0 = (float)iw0, dw1 = (float)(iw1 - iw0), dw2 = (float)(iw2 - iw0);
  float idet = (16.0f / 65536.0f) / det;
  float B = (dw1 * dy2 - dw2 * dy1) * idet, C = (dx1 * dw2 - dx2 * dw1) * idet;
  float wr = w0 * (1.0f / 65536.0f) + C * ((yc - y0) * (1.0f / 16.0f)) + B * (0.5f - x0 * (1.0f / 16.0f));
  int wlo = iw0 < iw1 ? iw0 : iw1, whi = iw0 < iw1 ? iw1 : iw0;
  wlo = iw2 < wlo ? iw2 : wlo, whi = iw2 > whi ? iw2 : whi;
  if ((kind == RK_SOLID || kind == RK_FAR) && B > -0.05f && B < 0.05f && C > -0.05f && C < 0.05f && wlo >= 64 &&
      whi <= 65535 - 64) {
    /* (the depths well inside the range, gently sloping: kept in range by themselves; qr from the first row's first
       pixel, whose depth is in range) */
    int pa0 = e[rm > ra ? 0 : 1].xa >> 16;
    const float k29 = 536870912.0f;
    uint32_t bq = (uint32_t)(int32_t)(B * k29), cq = (uint32_t)(int32_t)(C * k29);
    uint32_t qr = (uint32_t)(int32_t)((wr + B * (float)pa0) * k29) - bq * (uint32_t)pa0;
    if (rm > ra) rows_z(&e[0], rm - ra, qr, cq, bq, prow, zrow, col);
    if (rb > rm) rows_z(&e[1], rb - rm, qr + cq * (uint32_t)(rm - ra), cq, bq, prow + (rm - ra) * SCREEN_W,
                        zrow + (rm - ra) * SCREEN_W, col);
    return;
  }
  if (kind == RK_FAR) kind = RK_SOLID;
  if (rm > ra) rows_any(&e[0], rm - ra, ra, kind, wr, B, C, prow, zrow, col);
  if (rb > rm)
    rows_any(&e[1], rb - rm, rm, kind, wr + C * (float)(rm - ra), B, C, prow + (rm - ra) * SCREEN_W,
             zrow + (rm - ra) * SCREEN_W, col);
}

/* every triangle crossing the strip: the mountains (painted, the farthest first), the cars (nearest: they hide most),
   the track (near and far), then the shadow and the ghost */
void rd_draw(void) {
  int ys = gfx_y0, ye = gfx_y1;
  rd_tris = ntris + nback;
  if (back_new) back_build(), back_new = false;
  background(ys, ye);
  /* (a triangle meets rows ys..ye - 1 when y0 <= the last's middle and y2 > the first's) */
  int lo = ys * 16 + 8, hi = (ye - 1) * 16 + 8;
  for (int k = nmount0; k < nmount1; k++) {
    const tri *t = &tris[MAX_TRIS - 1 - k];
    if (t->y[0] <= hi && t->y[2] > lo) raster(t, ys, ye);
  }
  for (int k = 0; k < nmount0; k++) {
    const tri *t = &tris[MAX_TRIS - 1 - k];
    if (t->kind == RK_SOLID && t->y[0] <= hi && t->y[2] > lo) raster(t, ys, ye);
  }
  for (int i = 0; i < ntris; i++) {
    const tri *t = &tris[i];
    if (t->y[0] <= hi && t->y[2] > lo) raster(t, ys, ye);
  }
  for (int k = 0; k < nmount0; k++) {
    const tri *t = &tris[MAX_TRIS - 1 - k];
    if (t->kind != RK_SOLID && t->y[0] <= hi && t->y[2] > lo) raster(t, ys, ye);
  }
}
