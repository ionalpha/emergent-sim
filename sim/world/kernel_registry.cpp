#include "world/kernel_registry.hpp"

#include "sim/sim.h"

#include <cstring>

namespace sim
{
const KernelBinary* findKernel(const char* name)
{
    if (!name)
        return nullptr;
    for (std::size_t i = 0; i < kKernelRegistryCount; ++i)
        if (std::strcmp(kKernelRegistry[i].name, name) == 0)
            return &kKernelRegistry[i];
    return nullptr;
}
} // namespace sim

extern "C" const uint8_t* sim_kernel_spirv(const char* name, size_t* out_size)
{
    const sim::KernelBinary* k = sim::findKernel(name);
    if (out_size)
        *out_size = k ? k->size : 0;
    return k ? k->spirv : nullptr;
}
