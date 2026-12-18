/* Rigid bodies system C API. The room's shell and loose objects are boxes stepped by Jolt Physics;
 * their poses are read through the object functions in sim/sim.h. */
#ifndef SIM_RIGID_BODIES_H
#define SIM_RIGID_BODIES_H

#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_SHAKE_MAX_STRENGTH 20.0f

/* Queues an upward impulse with a fixed spread on every dynamic body, applied by the next step.
 * `actor` is the object acting (a player's character) or SIM_NO_OBJECT for the world itself.
 * Returns 1 if queued; 0, queueing nothing, if the actor does not exist or strength is not a
 * finite value in 0..SIM_SHAKE_MAX_STRENGTH, or the combined strength across all actors
 * would exceed that same limit this step. */
int32_t sim_world_input_shake(SimWorld* world, SimObjectId actor, float strength);

#ifdef __cplusplus
}
#endif

#endif
