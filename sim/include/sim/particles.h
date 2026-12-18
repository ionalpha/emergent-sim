#pragma once
#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* particles: write up to capacity packed xyz (m), settled (0/1) records.
 * Returns records written, available count for null output, zero for null world. */
int sim_particles_read(const SimWorld* world, float* records, int capacity);

#ifdef __cplusplus
}
#endif
