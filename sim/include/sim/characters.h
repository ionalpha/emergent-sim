/* Characters system C API. A character is a player's body in the world: an upright capsule that
 * walks, jumps and pushes loose objects. Each character is driven only by inputs addressed to it,
 * so in co-op every player is an input stream for one character id. A spectator has no character
 * and sends nothing; watching never changes the simulation. */
#ifndef SIM_CHARACTERS_H
#define SIM_CHARACTERS_H

#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_CHARACTER_RADIUS 0.3f
#define SIM_CHARACTER_HEIGHT 1.75f     /* feet to top of head */
#define SIM_CHARACTER_EYE_HEIGHT 1.6f  /* feet to eyes; a first-person camera goes here */

#define SIM_MOVE_JUMP 1u
#define SIM_MOVE_SPRINT 2u

/* One step's worth of intent for one character. */
typedef struct SimCharacterInput
{
    float move_x; /* wish direction in world space, on the floor plane; longer than 1 is scaled to 1 */
    float move_z;
    float yaw;    /* facing, radians about +Y; 0 faces -Z. Carried for presentation and later use */
    uint32_t flags; /* SIM_MOVE_* */
} SimCharacterInput;

typedef struct SimCharacterState
{
    float feet[3];     /* bottom of the capsule */
    float velocity[3]; /* metres per second */
    float yaw;
    int32_t grounded;  /* 1 if standing on something this step */
} SimCharacterState;

/* Adds a character standing with its feet at `feet`. Takes effect at once and is part of the state
 * from now on, so every peer must add the same characters between the same steps. Returns the new
 * object's id, or SIM_NO_OBJECT if the position is not finite. */
SimObjectId sim_world_add_character(SimWorld* world, const float feet[3]);

/* Queues this step's input for a character. If several are queued before one step, the last one
 * counts. A character with no input for a step stands still (and still falls). Returns 1 if
 * queued; 0, queueing nothing, if `character` is not a character, a value is not finite, or
 * flags has unknown bits. */
int32_t sim_world_input_character(SimWorld* world, SimObjectId character, const SimCharacterInput* input);

/* Returns 1 and fills `out_state`, or 0 if `character` is not a character. */
int32_t sim_world_character_state(const SimWorld* world, SimObjectId character, SimCharacterState* out_state);

#ifdef __cplusplus
}
#endif

#endif
