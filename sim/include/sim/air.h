#pragma once
#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SimFan
{
    float hub[3]; /* world metres */
    float direction[3]; /* unit vector along the shaft */
    float turns; /* rotor phase in [0,1) */
} SimFan;

typedef struct SimWake
{
    float start[3], motion[3], half_size[3]; /* metres over the last step */
} SimWake;

/* Read by zero-based index in placement or object order. Return 0 for null
   arguments or an absent index, otherwise 1. No reads advance the world. */
int sim_air_fan(const SimWorld* world, int index, SimFan* out);
int sim_air_wake(const SimWorld* world, int index, SimWake* out);
/* World metres in, velocity in m/s out. Returns 0 on null or nonfinite input. */
int sim_air_sample(const SimWorld* world, const float point[3], float velocity[3]);

#ifdef __cplusplus
}
#endif
