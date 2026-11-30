/* The physics state hashed after every step, for host/physcheck.py: included at the end of a translation unit
 * that has included a physics implementation (host/phys_new.c: src/physics.c, host/phys_ref.c: physics_ref.c,
 * the original kept as it was) with its entry points renamed *_impl. Wrappers with the real names call them,
 * and fold into the hash every query the game makes (raycasts, collisions) and, after each step, every body,
 * contact, warm start entry, joint, joint solver state, collision event and object. ND_PHASH=file: one line per
 * step, "step hash". */
#undef phys_step
#undef phys_raycast_ex
#undef phys_raycast
#undef phys_collision
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint64_t ph_h = 1469598103934665603ull;
static FILE *ph_out;
static int ph_on = -1;
static long ph_steps;

static FILE *ph_dump; /* ND_PHDUMP=step: that step's state, word by word, on stderr (to find where two differ) */
static void ph_mix(const void *p, size_t n, const char *what) {
  const uint8_t *b = p;
  for (size_t i = 0; i < n; i++) ph_h = (ph_h ^ b[i]) * 1099511628211ull;
  if (ph_dump) {
    uint32_t w = 0;
    memcpy(&w, p, n < 4 ? n : 4);
    fprintf(ph_dump, "%s %08x\n", what, w);
  }
}
#define PH(v) ph_mix(&(__typeof__(v)){(v)}, sizeof(v), #v)

static bool ph_enabled(void) {
  if (ph_on < 0) {
    const char *f = getenv("ND_PHASH");
    ph_out = f ? fopen(f, "w") : 0;
    ph_on = ph_out != 0;
  }
  return ph_on;
}

static void ph_vec(vec3 v) { PH(v.x), PH(v.y), PH(v.z); }

static void ph_state(void) {
  PH(nbodies), PH(njoints), PH(ncon), PH(nwarm), PH(nevents), PH(nobj), PH(nelems);
  ph_vec(phys_gravity);
  for (int i = 0; i < nbodies; i++) {
    const Body *b = &bodies[i];
    PH(b->obj), PH(b->invm), PH(b->invi), PH(b->mass), PH(b->inertia), PH(b->x), PH(b->y), PH(b->z), PH(b->a);
    PH(b->rot.x), PH(b->rot.y), PH(b->rot.z), PH(b->rot.w);
    PH(b->m00), PH(b->m01), PH(b->m10), PH(b->m11), PH(b->m02), PH(b->m12), PH(b->m20), PH(b->m21), PH(b->m22);
    PH(b->vx), PH(b->vy), PH(b->w), PH(b->pvx), PH(b->pvy), PH(b->pw), PH(b->fx), PH(b->fy), PH(b->tq);
    PH(b->lockx), PH(b->locky), PH(b->lockr), PH(b->vz), PH(b->pvz), PH(b->lockz);
    ph_vec(b->spin3);
    PH(b->nel), PH(b->wgrp), PH(b->bound), PH(b->zmin), PH(b->zmax);
    for (int e = 0; e < b->nel; e++) {
      const Elem *el = &b->el[e];
      PH(el->circle), PH(el->cx), PH(el->cy), PH(el->hx), PH(el->hy), PH(el->z0), PH(el->z1);
    }
  }
  for (int i = 0; i < ncon; i++) {
    const Contact *c = &con[i];
    PH(c->a), PH(c->b), PH(c->sobj), PH(c->acirc), PH(c->z3), PH(c->px), PH(c->py), PH(c->nx), PH(c->ny), PH(c->nz);
    PH(c->jz), PH(c->depth), PH(c->mu), PH(c->rest), PH(c->jn), PH(c->jt), PH(c->jp), PH(c->mn), PH(c->mt);
    PH(c->bias), PH(c->pbias), PH(c->rax), PH(c->ray), PH(c->rbx), PH(c->rby);
  }
  for (int i = 0; i < nwarm; i++) {
    const Warm *w = &warm[i];
    PH(w->a), PH(w->o), PH(w->lx), PH(w->ly), PH(w->jn), PH(w->jt);
  }
  JointExtTmp *et = etmp;
  for (int i = 0; i < njoints; i++) {
    const Joint *j = &joints[i];
    PH(j->a), PH(j->b), PH(j->sobj), PH(j->spring), ph_vec(j->la), ph_vec(j->lb), ph_vec(j->axx), PH(j->ref);
    for (int k = 0; k < 3; k++) PH(j->lo[k]), PH(j->hi[k]);
    if (j->ext)
      for (int k = 0; k < 3; k++) PH(j->ext->k[k]), PH(j->ext->c[k]), PH(j->ext->mv[k]), PH(j->ext->mf[k]);
    const JointTmp *t = &jtmp[i];
    for (int k = 0; k < 3; k++) PH(t->accl[k]), PH(t->acch[k]);
    PH(t->pass);
    if (j->ext) {
      for (int k = 0; k < 3; k++) PH(et->acc[k]), PH(et->accm[k]), PH(et->spt[k]), PH(et->splo[k]), PH(et->sphi[k]);
      et++;
    }
  }
  for (int i = 0; i < nevents; i++)
    PH(events[i].a), PH(events[i].b), PH(events[i].imp), PH(events[i].nx), PH(events[i].ny);
  for (int i = 0; i < nobj; i++) {
    const Obj *o = &objs[i];
    ph_vec(o->pos), PH(o->rot.x), PH(o->rot.y), PH(o->rot.z), PH(o->rot.w), PH(o->mass), PH(o->flags), PH(o->mat);
    PH(o->body), PH(o->lockp), PH(o->lockr);
  }
}

void phys_step(void) {
  phys_step_impl();
  if (!ph_enabled()) return;
  ph_dump = getenv("ND_PHDUMP") && atol(getenv("ND_PHDUMP")) == ph_steps ? stderr : 0;
  ph_state();
  ph_dump = 0;
  fprintf(ph_out, "%ld %016llx\n", ph_steps++, (unsigned long long)ph_h);
}

bool phys_raycast_ex(vec3 from, vec3 to, vec3 *hit, int *obj, int ignore) {
  bool r = phys_raycast_ex_impl(from, to, hit, obj, ignore);
  ph_vec(from), ph_vec(to), PH(ignore), PH(r);
  if (r) ph_vec(*hit), PH(*obj);
  return r;
}

bool phys_raycast(vec3 from, vec3 to, vec3 *hit, int *obj) {
  bool r = phys_raycast_impl(from, to, hit, obj);
  ph_vec(from), ph_vec(to), PH(r);
  if (r) ph_vec(*hit), PH(*obj);
  return r;
}

bool phys_collision(int o, int *other, float *impulse, vec3 *normal) {
  bool r = phys_collision_impl(o, other, impulse, normal);
  PH(o), PH(r);
  if (r) PH(*other), PH(*impulse), ph_vec(*normal);
  return r;
}
