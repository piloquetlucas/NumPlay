/* src/physics.c with its state hashed after every step (phys_hash.h): host/physcheck.py */
#define phys_step phys_step_impl
#define phys_raycast_ex phys_raycast_ex_impl
#define phys_raycast phys_raycast_impl
#define phys_collision phys_collision_impl
#include "../src/physics.c"
#include "phys_hash.h"
