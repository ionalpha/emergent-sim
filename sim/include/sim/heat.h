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

/* Largest absolute value a heat cell may hold (16.16, a little under 1024 degrees C). With it,
 * (other - self) * k stays inside int32 for every accepted conductivity, so the kernel never wraps.
 * A description whose ambient_heat or source_amount is larger is refused. A step that would push
 * any cell past it faults the world (sim_world_fault) and leaves the field as it was. */
#define SIM_HEAT_MAX_ABS 67108863

/* Heat capacity of air in millijoules per cubic metre per kelvin: 1.2 kg/m^3 at 1005 J/(kg K).
 * A cell holds cell_size^3 of it; a heater's watts become degrees per step through this. */
#define SIM_AIR_HEAT_CAPACITY_MJ_PER_M3_K 1206000.0

/* Largest accepted heat capacity of one cell in millijoules per degree (see grid_energy_mj below).
 * A larger cell_size is refused so the energy sum cannot overflow int64. */
#define SIM_HEAT_MAX_CELL_CAPACITY_MJ 33554432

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

/* Mean cell temperature, 16.16 Celsius, rounded down. This is the value other systems read as the
 * air temperature; it is refreshed at the end of every heat step. 0 if the world is null. */
int32_t sim_world_heat_mean(const SimWorld* world);

/* sim_world_measure keys answered by heat, both in millijoules:
 *   grid_energy_mj  energy of the grid relative to 0 C: sum of cells * capacity, rounded down
 *   source_mj       energy the radiator has added since the world was created
 * A cell holds cell_size^3 m^3 of air at 1206 J per m^3 per K (1.2 kg/m^3 at 1005 J/kg/K),
 * rounded to whole millijoules per degree. With no source and no fault, grid_energy_mj is
 * constant; otherwise grid_energy_mj - source_mj stays at its starting value. */

/* ---- Chunked field -----------------------------------------------------------------------------
 * The same rule on a grid cut into cubic chunks. Each chunk keeps a one-cell halo of its
 * neighbours' faces, refreshed before every step, so the result is bit-identical to one
 * continuous grid of the same size (a world with the same cells, conductivity, divisor and source).
 * Outer faces are walls. A chunk whose last step changed nothing and whose halo has not changed
 * sleeps: the step skips it, and a neighbour whose face changes (or sim_heat_chunks_add) wakes it.
 * Sleeping saves time and never changes a value. */

typedef struct SimHeatChunks SimHeatChunks;

typedef struct SimHeatChunksDesc
{
    int32_t chunk_cells;                            /* edge of every chunk, 1..64 */
    int32_t chunks_x, chunks_y, chunks_z;           /* chunks per axis; chunk_cells * chunks <= 512, and
                                                       (chunk_cells + 2)^3 * all chunks <= 2^25 */
    int32_t ambient_heat;                           /* starting heat of every cell, |v| <= SIM_HEAT_MAX_ABS */
    int32_t conductivity;                           /* as SimWorldDesc */
    int32_t divisor;                                /* as SimWorldDesc */
    int32_t source_x, source_y, source_z;           /* global cell, or all three -1 for none */
    int32_t source_amount;                          /* added to that cell per step, |v| <= SIM_HEAT_MAX_ABS;
                                                       0 means no source */
} SimHeatChunksDesc;

/* NULL if the description is out of range or memory runs out. Sleeping starts enabled. */
SimHeatChunks* sim_heat_chunks_create(const SimHeatChunksDesc* desc);
void sim_heat_chunks_destroy(SimHeatChunks* chunks);

/* Independent copy, sleeping state included. NULL for a null source or no memory. */
SimHeatChunks* sim_heat_chunks_clone(const SimHeatChunks* source);

/* Turns sleeping on or off. Off steps every chunk every time, which is the reference the sleeping
 * result must equal. Does nothing to a null object. */
void sim_heat_chunks_set_sleep(SimHeatChunks* chunks, int32_t enabled);

/* Adds `amount` to one cell and wakes its chunk. Returns 1, or 0 and changes nothing if the cell is
 * outside the grid or the result would pass SIM_HEAT_MAX_ABS. */
int32_t sim_heat_chunks_add(SimHeatChunks* chunks, int32_t x, int32_t y, int32_t z, int32_t amount);

/* One step. Returns 1, or 0 if the object is null or already faulted, or if the step would pass
 * SIM_HEAT_MAX_ABS in any cell; then the field is exactly as it was and
 * sim_heat_chunks_fault says why. */
int32_t sim_heat_chunks_step(SimHeatChunks* chunks);
const char* sim_heat_chunks_fault(const SimHeatChunks* chunks); /* "" while healthy */

/* Chunks the last step computed, and chunks in total. 0 for a null object. */
int32_t sim_heat_chunks_active(const SimHeatChunks* chunks);
int32_t sim_heat_chunks_count(const SimHeatChunks* chunks);

/* Writes the whole grid as one continuous field (x fastest, then y, then z), the same layout as
 * sim_world_heat_cells. Returns the number of cells written, or 0 if `capacity` is too small. */
size_t sim_heat_chunks_read(const SimHeatChunks* chunks, int32_t* out, size_t capacity);

/* Exact sum of every cell. */
int64_t sim_heat_chunks_total(const SimHeatChunks* chunks);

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

/* The same mirror for a chunked field: the GPU steps the one continuous grid (every chunk, no
 * sleeping), so matching proves chunks, halos and sleeping give the bits of a plain grid. Create
 * it, then call sim_heat_gpu_step once per sim_heat_chunks_step. NULL on the same failures as
 * sim_heat_gpu_create. */
SimHeatGpu* sim_heat_chunks_gpu_create(const SimHeatChunks* chunks, const SimComputeHost* host);

/* As sim_heat_gpu_matches, against a chunked field. */
int32_t sim_heat_chunks_gpu_matches(const SimHeatGpu* gpu, const SimHeatChunks* chunks);

#ifdef __cplusplus
}
#endif

#endif
