#pragma once

#include "core/grid.hpp"
#include "sim/heat.h"
#include "world/system.hpp"

#include <cstdint>
#include <vector>

namespace sim
{
// [numthreads(4, 4, 4)] in kernels/heat_diffuse.slang.
constexpr std::int32_t kHeatGroupSize = 4;

// Heat on the room grid, stepped on the CPU by the Slang-generated kernel.
// Two buffers: each step reads `current` and writes `next`, then they swap.
class HeatSystem final : public System
{
public:
    // Returns nullptr if the description's heat fields are out of range.
    static std::unique_ptr<HeatSystem> create(const SimWorldDesc& desc);

    void step(WorldState& world) override;
    void hashState(Hasher& hasher) const override;
    bool restoreFrom(const System& source) override
    {
        m_current = static_cast<const HeatSystem&>(source).m_current;
        return true;
    }

    const SimHeatParams& params() const { return m_params; }
    const std::vector<std::int32_t>& cells() const { return m_current; }
    std::int64_t total() const;

private:
    HeatSystem() = default;

    GridSize m_grid;
    SimHeatParams m_params{};
    std::vector<std::int32_t> m_current;
    std::vector<std::int32_t> m_next;
};
} // namespace sim
