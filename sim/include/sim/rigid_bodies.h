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

/* A motor on a scene hinge (a "joints" entry with a "motor"). */
typedef struct SimDrive
{
    SimObjectId body; /* the body the motor turns */
    int32_t on;       /* 1 on, 0 off */
    float target;     /* rad/s: a speed motor's target speed, or a sweep's rate */
    float angle;      /* rad: the body's turn about the hinge axis relative to the joint's other body, from where it was placed */
    float speed;      /* rad/s: the body's angular speed about the hinge axis relative to the joint's other body */
} SimDrive;

/* Reads motor `index` (zero-based, in the scene's joint order) as of the last step. Returns 1, or 0
 * for a null argument or an absent index. */
int32_t sim_world_drive(const SimWorld* world, int32_t index, SimDrive* out);

/* Queues a switch of the motor that turns `body`, applied by the next step: `on` 1 runs it, 0 lets it
 * coast (a speed motor) or holds it where it is (a sweep). Of several queued for one motor, the last
 * counts. `actor` is SIM_NO_OBJECT for a world event (the session's host only), or the character
 * reaching for the switch. Returns 1 if queued; 0, queueing nothing, if no motor turns `body`, `on`
 * is neither 0 nor 1, the world is faulted, or `actor` is not a character or the motor has no
 * switch a character may use. Whether the character is close enough is decided when the step
 * applies it: out of reach changes nothing. */
int32_t sim_world_input_drive(SimWorld* world, SimObjectId actor, SimObjectId body, int32_t on);

#ifdef __cplusplus
}
#endif

#endif
