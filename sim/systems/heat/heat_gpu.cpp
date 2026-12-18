// The heat kernel on the host's GPU, through SimComputeHost. The binding layout here must match
// the globals of kernels/heat_diffuse.slang: 0 params, 1 current, 2 next.

#include "heat.hpp"

#include "world/world.hpp"

#include <cstring>
#include <new>
#include <vector>

struct SimHeatGpu
{
    SimComputeHost host{};
    SimHeatParams params{};
    std::size_t count = 0;
    SimGpuHandle kernel = 0;
    SimGpuHandle paramsBuffer = 0;
    SimGpuHandle fields[2] = {0, 0};
    int current = 0; // fields[current] holds the latest heat
};

extern "C" void sim_heat_gpu_destroy(SimHeatGpu* gpu);

namespace
{
bool hostComplete(const SimComputeHost& h)
{
    return h.buffer_create && h.buffer_read && h.kernel_create && h.dispatch && h.release;
}

std::uint32_t groupsFor(std::int32_t cells)
{
    return static_cast<std::uint32_t>((cells + sim::kHeatGroupSize - 1) / sim::kHeatGroupSize);
}
SimHeatGpu* createGpu(const SimHeatParams& params, const std::vector<std::int32_t>& field, const SimComputeHost* host)
{
    if (!host || !hostComplete(*host))
        return nullptr;
    std::size_t spirvSize = 0;
    const std::uint8_t* spirv = sim_kernel_spirv("heat_diffuse", &spirvSize);
    if (!spirv)
        return nullptr;

    auto* gpu = new (std::nothrow) SimHeatGpu;
    if (!gpu)
        return nullptr;
    gpu->host = *host;
    gpu->params = params;
    gpu->count = field.size();

    void* user = host->user;
    const std::size_t bytes = gpu->count * sizeof(std::int32_t);
    gpu->kernel = host->kernel_create(user, "heat_diffuse", spirv, spirvSize, 3);
    gpu->paramsBuffer = host->buffer_create(user, &gpu->params, sizeof(gpu->params));
    gpu->fields[0] = host->buffer_create(user, field.data(), bytes);
    gpu->fields[1] = host->buffer_create(user, field.data(), bytes);
    if (!gpu->kernel || !gpu->paramsBuffer || !gpu->fields[0] || !gpu->fields[1])
    {
        sim_heat_gpu_destroy(gpu);
        return nullptr;
    }
    return gpu;
}
} // namespace

extern "C" {

SimHeatGpu* sim_heat_gpu_create(const SimWorld* world, const SimComputeHost* host)
{
    const auto* heat = sim::findSystem<sim::HeatSystem>(world);
    if (!heat)
        return nullptr;
    return createGpu(heat->params(), heat->cells(), host);
}

SimHeatGpu* sim_heat_chunks_gpu_create(const SimHeatChunks* chunks, const SimComputeHost* host)
{
    if (!chunks)
        return nullptr;
    const auto* c = reinterpret_cast<const sim::HeatChunks*>(chunks);
    return createGpu(c->continuousParams(), c->field(), host);
}

void sim_heat_gpu_destroy(SimHeatGpu* gpu)
{
    if (!gpu)
        return;
    for (SimGpuHandle h : {gpu->fields[1], gpu->fields[0], gpu->paramsBuffer, gpu->kernel})
        if (h)
            gpu->host.release(gpu->host.user, h);
    delete gpu;
}

int32_t sim_heat_gpu_step(SimHeatGpu* gpu)
{
    if (!gpu)
        return 0;
    const SimGpuHandle buffers[3] = {gpu->paramsBuffer, gpu->fields[gpu->current], gpu->fields[1 - gpu->current]};
    if (!gpu->host.dispatch(gpu->host.user, gpu->kernel, buffers, 3, groupsFor(gpu->params.size_x),
                            groupsFor(gpu->params.size_y), groupsFor(gpu->params.size_z)))
        return 0;
    gpu->current = 1 - gpu->current;
    return 1;
}

int32_t sim_heat_gpu_matches(const SimHeatGpu* gpu, const SimWorld* world)
{
    const auto* heat = sim::findSystem<sim::HeatSystem>(world);
    if (!gpu || !heat)
        return -1;
    if (heat->cells().size() != gpu->count)
        return 0;
    std::vector<std::int32_t> read(gpu->count);
    if (!gpu->host.buffer_read(gpu->host.user, gpu->fields[gpu->current], read.data(),
                               read.size() * sizeof(std::int32_t)))
        return -1;
    return std::memcmp(read.data(), heat->cells().data(), read.size() * sizeof(std::int32_t)) == 0 ? 1 : 0;
}

int32_t sim_heat_chunks_gpu_matches(const SimHeatGpu* gpu, const SimHeatChunks* chunks)
{
    if (!gpu || !chunks)
        return -1;
    const std::vector<std::int32_t> field = reinterpret_cast<const sim::HeatChunks*>(chunks)->field();
    if (field.size() != gpu->count)
        return 0;
    std::vector<std::int32_t> read(gpu->count);
    if (!gpu->host.buffer_read(gpu->host.user, gpu->fields[gpu->current], read.data(),
                               read.size() * sizeof(std::int32_t)))
        return -1;
    return std::memcmp(read.data(), field.data(), read.size() * sizeof(std::int32_t)) == 0 ? 1 : 0;
}

} // extern "C"
