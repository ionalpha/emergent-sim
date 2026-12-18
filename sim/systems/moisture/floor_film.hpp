#pragma once
#include "core/hash.hpp"
#include <algorithm>
#include <array>
#include <cstdint>

namespace sim
{
// A bounded horizontal patch. Store mg, so a shallow edge can retain the last drop.
struct FloorFilm
{
    using Mass = std::int64_t;
    static constexpr int width = 24, rows = 16;
    std::array<Mass, width * rows> cells{};

    void spread()
    {
        // All edges read the same time slice. A cell gives at most 1/8 to each neighbour.
        auto next = cells;
        auto exchange = [&](int a, int b) {
            const Mass flow = (cells[a] - cells[b]) / 8;
            next[a] -= flow;
            next[b] += flow;
        };
        for (int i = 0; i < width * rows; ++i)
        {
            if (i % width != width - 1)
                exchange(i, i + 1);
            if (i + width < width * rows)
                exchange(i, i + width);
        }
        cells = next;
    }

    void hash(Hasher& h) const
    {
        for (const auto mg : cells)
            h.value(mg);
    }
};
} // namespace sim
