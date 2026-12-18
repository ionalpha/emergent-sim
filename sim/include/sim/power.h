/* Power system C API. Props with a `power` aspect have ports that supply watts (a socket) or draw
 * them (a fan's motor); a seated plug joins an appliance's port to a socket's, and every set of
 * joined ports is one network that shares its supply among its loads. */
#ifndef SIM_POWER_H
#define SIM_POWER_H

#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_POWER_SOURCE 0 /* a port that supplies watts */
#define SIM_POWER_LOAD 1   /* a port that draws watts */

/* A prop's share of what its loads ask, as SIM_POWER_FULL for all of it. */
#define SIM_POWER_FULL 65536

typedef struct SimPowerPort
{
    SimObjectId object; /* the placed prop the port belongs to */
    int32_t role;       /* SIM_POWER_SOURCE or SIM_POWER_LOAD */
    int32_t watts;      /* W: what a source can supply or a load asks */
    int32_t delivered;  /* W, after the last step: what a load receives or a source gives */
    int32_t network;    /* index of the first port of the network it is in; ports joined by seated plugs share it */
} SimPowerPort;

/* Number of ports in the world, in placement order and then the order each prop lists them; 0 for
 * a null world. */
int32_t sim_world_power_port_count(const SimWorld* world);
/* Fills `out` for the port at zero-based `index`. Returns 1, or 0 for a null argument or an index
 * out of range. */
int32_t sim_world_power_port(const SimWorld* world, int32_t index, SimPowerPort* out);
/* The share of what `object`'s loads asked that they received in the last step, 0..SIM_POWER_FULL;
 * -1 for an object with no load or a null world. */
int32_t sim_world_power_supply(const SimWorld* world, SimObjectId object);

#ifdef __cplusplus
}
#endif

#endif
