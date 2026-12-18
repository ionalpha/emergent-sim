#pragma once
#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* An isolated tabletop experiment. All quantities are milligrams. Rows run across
 * the board, columns run downhill. Towel and paper start at the columns below. */
enum { SIM_SPILL_X = 32, SIM_SPILL_Z = 12, SIM_CLOTH_X = 14, SIM_PAPER_X = 25, SIM_WICK = 6 };

typedef struct SimSpillInput
{
    int32_t tilt;       /* 0 upright to 1000 inverted */
    int32_t tray;       /* 0 or 1, catch new flow */
    int32_t towel;      /* 0 lifted, 1 touching the board */
    int32_t fill;       /* initial dose, 1..1000000 */
    int32_t rate;       /* maximum pour per tick, 1..1000000 */
    int32_t slope;      /* downhill head per column, 0..10000 */
    int32_t lip;        /* extra head to cross the sill, 0..1000000 */
    int32_t capacity;   /* total towel capacity, 0..1000000 */
    int32_t wick;       /* maximum transfer per strip boundary per tick, 1..1000000 */
    int32_t paper_capacity; /* maximum uptake of the print, 0..1000000 */
} SimSpillInput;

typedef struct SimSpillState
{
    int32_t cup, stream, caught, floor_mg, cloth, paper;
    int32_t grid[SIM_SPILL_X * SIM_SPILL_Z];
    int32_t wet[SIM_WICK];
} SimSpillState;

/* Room floor film in mg, rows along +Z, tap above (X/2, 1). Returns 0 without
 * a configured film, on null arguments or fewer than X*Z entries, else 1. */
enum { SIM_FILM_X = 24, SIM_FILM_Z = 16 };
int sim_floor_read(const SimWorld* world, int64_t* cells, size_t count);

/* Toggle the aquarium leak next step. 1 if queued by the world or a nearby character,
 * 0 on invalid actor, absent vessel, fault or null world. */
int sim_tank_toggle(SimWorld* world, SimObjectId actor);

/* Queue one host event per tick. Only SIM_NO_OBJECT is valid. The first input
 * fixes fill through paper_capacity. Clear the experiment by creating a fresh world.
 * Both calls return 1 on success. Reads fail before the first committed step. */
int sim_world_spill(SimWorld* world, SimObjectId actor, const SimSpillInput* input);
int sim_world_spill_read(const SimWorld* world, SimSpillState* out);

#ifdef __cplusplus
}
#endif
