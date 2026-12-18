/* Hob system C API. A hob is a static prop with a `hob` block in its prop.json. A character
 * switches it on or off; while it is on, every loose box resting on its top face is warmed through
 * contact. The heat goes into the object's temperature (see the moisture system). */
#ifndef SIM_HOB_H
#define SIM_HOB_H

#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Queues a switch for the next step. `actor` is the character that reaches for the hob, `hob` the
 * hob's object id, `on` 1 to switch on and 0 to switch off. Of several queued for one hob, the last
 * counts. Returns 1 if queued; 0, queueing nothing, if `actor` is not a character, `hob` is not a
 * hob, `on` is neither 0 nor 1, or the world is faulted. Whether the character is close enough is
 * decided when the step applies the switch: out of reach changes nothing. */
int32_t sim_world_input_hob(SimWorld* world, SimObjectId actor, SimObjectId hob, int32_t on);

/* Returns 1 if `hob` is a hob and it is switched on, 0 if it is a hob and off, -1 if it is not a
 * hob. */
int32_t sim_world_hob_state(const SimWorld* world, SimObjectId hob);

#ifdef __cplusplus
}
#endif

#endif
