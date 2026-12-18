/* Heater system C API. A heater is a static prop with a `heater` block in its prop.json: a power in
 * watts, delivered either into the room air or into whatever rests on its top face. A heater with a
 * `switch` block starts off and a character switches it on and off; one without is always on. */
#ifndef SIM_HEATER_H
#define SIM_HEATER_H

#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Queues a switch for the next step. `actor` is the character that reaches for the heater, `heater`
 * the heater's object id, `on` 1 to switch on and 0 to switch off. Of several queued for one
 * heater, the last counts. Returns 1 if queued; 0, queueing nothing, if `actor` is not a character,
 * `heater` is not a heater with a switch, `on` is neither 0 nor 1, or the world is faulted. Whether
 * the character is close enough is decided when the step applies the switch: out of reach changes
 * nothing. */
int32_t sim_world_input_heater(SimWorld* world, SimObjectId actor, SimObjectId heater, int32_t on);

/* Returns 1 if `heater` is a heater and it is on (always 1 for one without a switch), 0 if it is a
 * heater and off, -1 if it is not a heater. */
int32_t sim_world_heater_state(const SimWorld* world, SimObjectId heater);

#ifdef __cplusplus
}
#endif

#endif
