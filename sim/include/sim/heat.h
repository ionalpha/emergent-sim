/* Heat system C API. Heat is a conserved quantity on the room grid. */
#ifndef SIM_HEAT_H
#define SIM_HEAT_H

#include "sim/compute.h"
#include "sim/sim.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Largest accepted SimWorldDesc.conductivity. A flow is (difference * k) in int32, so this
 * bound keeps temperature differences up to about 2000 degrees inside range. */
#define SIM_HEAT_MAX_CONDUCTIVITY 16

/* Kernel parameters, byte-identical to HeatParams in kernels/heat_diffuse.slang. GPU hosts
 * upload this struct as binding 0. */
typedef struct SimHeatParams
{
    int32_t size_x, size_y, size_z;
    int32_t conductivity;
    int32_t divisor;
    int32_t source_index; /* cell receiving source_amount each step, or -1 */
    int32_t source_amount;
    int32_t pad0;
} SimHeatParams;

/* Zeroed params if the world is null. */
SimHeatParams sim_world_heat_params(const SimWorld* world);

/* The current heat field, cells_x * cells_y * cells_z values, x fastest then y then z.
 * Valid until the next sim_world_step. NULL and *out_count = 0 if the world is null. */
const int32_t* sim_world_heat_cells(const SimWorld* world, size_t* out_count);

/* Exact sum of every cell. */
int64_t sim_world_heat_total(const SimWorld* world);

/* ---- GPU mirror ------------------------------------------------------------------------------
 * A copy of the heat field on the host's GPU, stepped by the same kernel compiled to SPIR-V.
 * Today it proves the GPU backend gives the same bits as the CPU one; the CPU field stays the
 * one the simulation uses. Any engine that implements SimComputeHost can run it. */

typedef struct SimHeatGpu SimHeatGpu;

/* Uploads the world's current heat field. `host` is copied; host->user must stay valid until
 * destroy. NULL if the world has no heat system, a host function is missing, or a GPU call fails. */
SimHeatGpu* sim_heat_gpu_create(const SimWorld* world, const SimComputeHost* host);
void sim_heat_gpu_destroy(SimHeatGpu* gpu);

/* One heat step on the GPU. Returns 1, or 0 if the dispatch failed. */
int32_t sim_heat_gpu_step(SimHeatGpu* gpu);

/* 1 if the GPU field is byte-identical to the world's heat field, 0 if it differs, -1 if it
 * could not be read back. */
int32_t sim_heat_gpu_matches(const SimHeatGpu* gpu, const SimWorld* world);

#ifdef __cplusplus
}
#endif

#endif
