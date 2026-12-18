#pragma once

#include <cstddef>
#include <cstdint>

namespace sim
{
// One kernel's SPIR-V, embedded at build time. The table is generated from the KERNELS each
// system declares (cmake/SimSystem.cmake) and ends with a null row.
struct KernelBinary
{
    const char* name;
    const std::uint8_t* spirv;
    std::size_t size;
};

extern const KernelBinary kKernelRegistry[];
extern const std::size_t kKernelRegistryCount;

const KernelBinary* findKernel(const char* name);
} // namespace sim
