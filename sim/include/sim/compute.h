/* GPU compute, provided by the host.
 *
 * The simulation never opens a GPU device of its own: the engine already owns one, and two
 * owners would compete for it. Instead a host fills in this table with its engine's calls
 * (Godot: RenderingDevice; another engine: its own compute API), and the simulation decides
 * what to create, bind and dispatch. Porting the GPU path to a new engine means implementing
 * these functions and nothing else.
 *
 * Kernels arrive as SPIR-V (see sim_kernel_spirv in sim/sim.h). A kernel reads and writes only
 * storage buffers, bound in order to bindings 0..count-1 of descriptor set 0.
 *
 * Handles are opaque to the simulation; 0 means "failed". Every call is synchronous: when
 * dispatch returns, the kernel has finished and its writes are visible to buffer_read.
 */
#ifndef SIM_COMPUTE_H
#define SIM_COMPUTE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t SimGpuHandle;

typedef struct SimComputeHost
{
    void* user; /* passed back as the first argument of every call */

    /* A storage buffer of `size` bytes holding a copy of `data`. */
    SimGpuHandle (*buffer_create)(void* user, const void* data, size_t size);
    /* Copies `size` bytes from the start of the buffer into `out`. Returns 1, or 0 on failure. */
    int32_t (*buffer_read)(void* user, SimGpuHandle buffer, void* out, size_t size);
    /* A compute pipeline from SPIR-V with one entry point, using `binding_count` storage buffers. */
    SimGpuHandle (*kernel_create)(void* user, const char* name, const uint8_t* spirv, size_t spirv_size,
                                  uint32_t binding_count);
    /* Runs the kernel with buffers[i] at binding i and waits for it. Returns 1, or 0 on failure. */
    int32_t (*dispatch)(void* user, SimGpuHandle kernel, const SimGpuHandle* buffers, uint32_t buffer_count,
                        uint32_t groups_x, uint32_t groups_y, uint32_t groups_z);
    /* Frees a buffer or kernel. Called once per handle; never with 0. */
    void (*release)(void* user, SimGpuHandle handle);
} SimComputeHost;

#ifdef __cplusplus
}
#endif

#endif
