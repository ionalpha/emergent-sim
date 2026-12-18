#include "sim/heat.h"
#include "support/world.hpp"

#include <chrono>
#include <cstdio>

namespace
{
using Clock = std::chrono::steady_clock;

bool measure(int scale)
{
    auto desc = simtest::bareRoomDesc();
    desc.cells_x *= scale;
    desc.cells_y *= scale;
    desc.cells_z *= scale;
    desc.cell_size /= static_cast<float>(scale);
    simtest::World world(desc);
    if (!world.ptr)
        return false;
    size_t count = 0;
    const auto* field = sim_world_heat_cells(world.ptr, &count);
    if (!field || count != static_cast<size_t>(desc.cells_x) * desc.cells_y * desc.cells_z)
        return false;

    constexpr int kSteps = 120;
    const auto start = Clock::now();
    for (int i = 0; i < kSteps; ++i)
        sim_world_step(world.ptr);
    const auto stepped = Clock::now();
    const auto hash = sim_world_state_hash(world.ptr);
    for (int i = 1; i < kSteps; ++i)
        if (sim_world_state_hash(world.ptr) != hash)
            return false;
    const auto hashed = Clock::now();
    if (sim_world_step_count(world.ptr) != kSteps)
        return false;

    using Micros = std::chrono::microseconds;
    std::printf("cells=%zu field_bytes=%zu steps=%d step_us=%lld hash_us=%lld\n",
                count, count * sizeof(*field), kSteps,
                static_cast<long long>(std::chrono::duration_cast<Micros>(stepped - start).count()),
                static_cast<long long>(std::chrono::duration_cast<Micros>(hashed - stepped).count()));
    return true;
}
} // namespace

int main()
{
    if (measure(1) && measure(2))
        return 0;
    std::puts("invalid workload");
    return 1;
}
