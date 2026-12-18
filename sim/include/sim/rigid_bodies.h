/* Rigid bodies system C API. The room's shell and loose objects are boxes stepped by Jolt Physics;
 * their poses are read through the object functions in sim/sim.h. */
#ifndef SIM_RIGID_BODIES_H
#define SIM_RIGID_BODIES_H

#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Send one grip command per character per step. Begin casts from eye height along aim
 * (a unit vector in world space). A miss holds nothing. Omit a command to drop.
 * Charge for up to 60 steps, then throw along the current aim. Throw without charging
 * for a light toss. Returns 1 when queued, 0 for a missing or faulted world, invalid
 * character, command or aim, or a second command for this character this step. */
enum { SIM_GRIP_BEGIN, SIM_GRIP_HOLD, SIM_GRIP_CHARGE, SIM_GRIP_THROW };
int32_t sim_world_input_grip(SimWorld* world, SimObjectId actor, const float aim[3], int32_t command);

enum { SIM_NET_COLS = 17, SIM_NET_ROWS = 6 };
typedef struct SimCurtain
{
    SimObjectId object;
    int32_t awake;
    float points[SIM_NET_ROWS * SIM_NET_COLS][3]; /* world metres, top row first, increasing Z */
} SimCurtain;

/* Zero-based scene order. Returns 0 for a missing curtain, world or output, 1 on success. */
int32_t sim_world_curtain(const SimWorld* world, int32_t index, SimCurtain* out);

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

/* One power cord of the scene (its "cables" entry): a chain of links from an appliance to a plug
 * that seats in a socket. */
typedef struct SimCable
{
    SimObjectId appliance; /* the placed prop the cord is fixed to */
    SimObjectId socket;    /* the placed prop the plug seats in */
    SimObjectId plug;      /* the plug body */
    SimObjectId first_link; /* the link joined to the appliance; the rest follow with consecutive ids */
    int32_t links;          /* number of links */
    int32_t seated;         /* 1 while the plug is in the socket, 0 once it is out */
    int32_t seating;        /* 1 while a character carries the plug to the socket (seated is 0 until it arrives) */
} SimCable;

/* Number of cables in the world; 0 for a null world. */
int32_t sim_world_cable_count(const SimWorld* world);
/* Fills `out` for the cable at zero-based `index` in scene order. Returns 1, or 0 for a null
 * argument or an index out of range. */
int32_t sim_world_cable(const SimWorld* world, int32_t index, SimCable* out);

/* Queues a character pulling a plug out (`seated` 0) or pushing it back into its socket (`seated`
 * 1), applied by the next step. Returns 1 if queued; 0, queueing nothing, if the actor is not a
 * character, `plug` is not a cable's plug, or `seated` is not 0 or 1. At step time it changes
 * nothing if the character's centre is farther from the plug than the cable's reach_m, if the plug
 * is already as asked, or (to seat) if the plug's tip is farther from the socket than seat_m.
 * Seating carries the plug to the socket at seat_speed_m_s over several steps (`seating` 1 in
 * SimCable meanwhile); pulling while it is carried stops it. */
int32_t sim_world_input_plug(SimWorld* world, SimObjectId actor, SimObjectId plug, int32_t seated);

#ifdef __cplusplus
}
#endif

#endif
