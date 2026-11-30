/* physics_ref.c (src/physics.c as it was before its speed-ups, kept as it was) with its state hashed after every
   step (phys_hash.h): host/physcheck.py checks the game plays exactly the same with either */
#define phys_step phys_step_impl
#define phys_raycast_ex phys_raycast_ex_impl
#define phys_raycast phys_raycast_impl
#define phys_collision phys_collision_impl
#include "physics_ref.c"
#include "phys_hash.h"

/* (the speed-ups' cache of the objects rays may hit: none before) */
void phys_ray_cache(void *buf, unsigned size) {
  (void)buf;
  (void)size;
}
