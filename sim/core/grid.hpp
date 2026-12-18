#pragma once

#include <cstddef>
#include <cstdint>

namespace sim
{
// Cells per axis of a dense grid. Cells are stored x fastest, then y, then z.
struct GridSize
{
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t z = 0;

    std::size_t cellCount() const
    {
        return static_cast<std::size_t>(x) * static_cast<std::size_t>(y) * static_cast<std::size_t>(z);
    }

    bool contains(std::int32_t cx, std::int32_t cy, std::int32_t cz) const
    {
        return cx >= 0 && cy >= 0 && cz >= 0 && cx < x && cy < y && cz < z;
    }

    // Same formula as cellIndex() in the Slang kernels.
    std::int32_t index(std::int32_t cx, std::int32_t cy, std::int32_t cz) const { return (cz * y + cy) * x + cx; }
};

// Workgroups needed to cover `cells` with groups of `groupSize` threads along one axis.
inline std::uint32_t groupsFor(std::int32_t cells, std::int32_t groupSize)
{
    return static_cast<std::uint32_t>((cells + groupSize - 1) / groupSize);
}
} // namespace sim
