#pragma once

#include <cstddef>
#include <cstdint>

// The calling convention of a Slang kernel compiled with -target cpp.
//
// slangc emits, for each entry point,
//     extern "C" void <entry>(ComputeVaryingInput*, void* entryPointParams, void* globalParams)
// where ComputeVaryingInput is a start and an exclusive end group id, and globalParams is a
// struct holding the kernel's global resources in declaration order. A StructuredBuffer is a
// pointer and an element count. The types below mirror that layout so systems can call kernels
// without including Slang's prelude. A system declares its globals struct with KernelBuffer
// fields in the same order as the .slang file, and static_asserts its parameter struct sizes.

namespace sim
{
struct KernelGroupId
{
    std::uint32_t x, y, z;
};

struct KernelGroupRange
{
    KernelGroupId start;
    KernelGroupId end; // exclusive
};
static_assert(sizeof(KernelGroupRange) == 24, "must match Slang's ComputeVaryingInput");

template <typename T>
struct KernelBuffer
{
    T* data;
    std::size_t count;
};

using CpuKernelEntry = void (*)(void* groupRange, void* entryPointParams, void* globalParams);

// Runs every group in [0, groups) on the calling thread.
template <typename Globals>
void dispatchCpu(CpuKernelEntry entry, KernelGroupId groups, Globals& globals)
{
    KernelGroupRange range{{0, 0, 0}, groups};
    entry(&range, nullptr, &globals);
}
} // namespace sim
