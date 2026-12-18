#pragma once

#include "core/grid.hpp"
#include "sim/heat.h"
#include "world/system.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace sim
{
// [numthreads(4, 4, 4)] in kernels/heat_diffuse.slang.
constexpr std::int32_t kHeatGroupSize = 4;

// Floor division by a positive divisor, so a negative sum rounds the same way a positive one does.
std::int64_t heatFloorDiv(std::int64_t a, std::int64_t b);

// How the source cell's heater is controlled, when the scene gives it a `heater` block. Without
// one the source adds its full amount every step.
struct AirHeaterControl
{
    std::int32_t unit = -1;         // index into WorldState::heaterOn of its on/off state, or -1: always on
    bool limited = false;           // true: no heat goes in once the source cell reaches `limitFixed`
    std::int32_t limitFixed = 0;    // 16.16 degrees Celsius
};

// Heat on the room grid, stepped on the CPU by the Slang-generated kernel.
// Two buffers: each step reads `current` and writes `next`, then they swap.
class HeatSystem final : public System
{
public:
    // Returns nullptr if the description's heat fields are out of range.
    static std::unique_ptr<HeatSystem> create(const SimWorldDesc& desc, WorldState* world = nullptr,
                                              const AirHeaterControl& control = {});

    void step(WorldState& world) override;
    void hashState(Hasher& hasher) const override;
    bool restoreFrom(const System& source) override;
    std::int64_t measure(const char* key) const override;

    const SimHeatParams& params() const { return m_params; }
    const std::vector<std::int32_t>& cells() const { return m_current; }
    std::int64_t total() const;
    // Mean cell value, rounded down; what other systems read as WorldState::airTemperatureFixed.
    std::int32_t meanFixed() const;

private:
    HeatSystem() = default;

    // Millijoules for a sum of 16.16 degrees: sum * capacity / 65536, rounded down, without
    // leaving int64 (create keeps the capacity and the cell count small enough).
    std::int64_t toMillijoules(std::int64_t fixedSum) const;

    WorldState* m_world = nullptr; // the world this system steps in; rebound by restoreFrom
    GridSize m_grid;
    SimHeatParams m_params{};
    std::int64_t m_capacityMj = 0;   // millijoules per degree for one cell
    AirHeaterControl m_control;      // derived from the scene; never changes after creation
    std::int64_t m_sourceFixed = 0;  // everything the source has added, 16.16 degrees summed over cells
    std::vector<std::int32_t> m_current;
    std::vector<std::int32_t> m_next;
};

// The same rule on a grid cut into cubic chunks with a one-cell halo, for the C API in sim/heat.h.
// It runs the unchanged kernel on each padded chunk: the halo cells hold copies of the
// neighbours' faces (or of the chunk's own face at a wall), so the interior reads exactly what
// it would read in one continuous grid. Halo cells step too and their results are discarded.
class HeatChunks
{
public:
    // nullptr if the description is out of range or memory runs out.
    static std::unique_ptr<HeatChunks> create(const SimHeatChunksDesc& desc);
    std::unique_ptr<HeatChunks> clone() const;

    void setSleep(bool enabled) { m_sleep = enabled; }
    bool add(std::int32_t x, std::int32_t y, std::int32_t z, std::int32_t amount);
    bool step();

    const std::string& fault() const { return m_fault; }
    std::int32_t active() const { return m_active; }
    std::int32_t count() const { return static_cast<std::int32_t>(m_chunks.size()); }
    GridSize grid() const { return m_grid; }
    // The whole grid as one continuous field, x fastest.
    std::vector<std::int32_t> field() const;
    std::int64_t total() const;
    // Parameters of the one continuous grid this field must equal (for the GPU mirror).
    SimHeatParams continuousParams() const;

private:
    HeatChunks() = default;

    struct Chunk
    {
        std::vector<std::int32_t> cur;  // padded (edge + 2)^3; the halo holds the faces last used
        std::vector<std::int32_t> next;
        SimHeatParams params{};         // padded size, and the source if it is in this chunk
        bool settled = false;           // the last compute changed nothing in the interior
    };

    std::size_t chunkIndex(std::int32_t cx, std::int32_t cy, std::int32_t cz) const
    {
        return (static_cast<std::size_t>(cz) * m_chunksY + cy) * m_chunksX + cx;
    }
    std::size_t padded(std::int32_t x, std::int32_t y, std::int32_t z) const
    {
        return (static_cast<std::size_t>(z) * m_pad + y) * m_pad + x;
    }
    // Refreshes the halo of chunk (cx, cy, cz). True if any halo value changed.
    bool fillHalo(std::int32_t cx, std::int32_t cy, std::int32_t cz);

    std::int32_t m_edge = 0;
    std::int32_t m_pad = 0; // edge + 2
    std::int32_t m_chunksX = 0, m_chunksY = 0, m_chunksZ = 0;
    GridSize m_grid;
    SimHeatChunksDesc m_desc{};
    bool m_sleep = true;
    bool m_hasSource = false;
    std::int32_t m_active = 0;
    std::string m_fault;
    std::vector<Chunk> m_chunks;
};
} // namespace sim
