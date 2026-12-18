#pragma once

#include "core/hash.hpp"
#include "sim/moisture.h"

#include <algorithm>
#include <array>

namespace sim
{
// A closed board with an open cup, an optional catch tray and two porous receivers.
struct Spill
{
    SimSpillInput controls{};
    SimSpillInput pending{};
    SimSpillState state{};
    bool moving = false;

    bool queue(const SimSpillInput& in)
    {
        if (pending.fill || in.tilt < 0 || in.tilt > 1000 || in.tray < 0 || in.tray > 1 ||
            in.towel < 0 || in.towel > 1 || in.fill < 1 || in.fill > 1000000 ||
            in.rate < 1 || in.rate > 1000000 || in.slope < 0 || in.slope > 10000 ||
            in.lip < 0 || in.lip > 1000000 || in.capacity < 0 || in.capacity > 1000000 ||
            in.wick < 1 || in.wick > 1000000 || in.paper_capacity < 0 || in.paper_capacity > 1000000)
            return false;
        if (controls.fill && (controls.fill != in.fill || controls.rate != in.rate ||
            controls.slope != in.slope || controls.lip != in.lip ||
            controls.capacity != in.capacity || controls.wick != in.wick || controls.paper_capacity != in.paper_capacity))
            return false;
        pending = in;
        return true;
    }

    void hash(Hasher& h) const
    {
        static_assert(sizeof(SimSpillInput) == 10 * sizeof(int32_t));
        static_assert(sizeof(SimSpillState) == (6 + SIM_SPILL_X * SIM_SPILL_Z + SIM_WICK) * sizeof(int32_t));
        h.value(controls);
        h.value(pending);
        h.value(state);
        h.value(moving);
    }

    void step()
    {
        if (pending.fill)
        {
            if (!controls.fill)
                state.cup = pending.fill;
            controls = pending;
            pending = {};
            moving = true;
        }
        if (!moving)
            return;
        moving = false;
        auto& s = state;
        const auto& c = controls;
        // The previous tick's stream lands before the next leaves the lip.
        if (c.tray)
            s.caught += s.stream;
        else
        {
            s.grid[(SIM_SPILL_Z / 2) * SIM_SPILL_X + 2] += s.stream;
            s.floor_mg += s.stream;
        }
        const int retained = c.fill * (1000 - c.tilt) / 1000;
        s.stream = std::clamp(s.cup - retained, 0, c.rate);
        s.cup -= s.stream;
        moving = s.stream > 0;

        // One signed flux per shared edge. Downhill uses at most half the source,
        // uphill at most a quarter, and each lateral edge at most an eighth.
        std::array<int, SIM_SPILL_X * SIM_SPILL_Z> delta{};
        auto edge = [&](int i, int j, int fall, int lip, int divisor) {
            const int a = s.grid[i], b = s.grid[j];
            const int head = a + fall - b;
            const int flow = head > lip ? std::min((head - lip) / divisor, a / (fall ? 2 : divisor))
                                         : -std::min(std::max(0, -head - lip) / divisor, b / divisor);
            delta[i] -= flow;
            delta[j] += flow;
            moving |= flow != 0;
        };
        for (int z = 0; z < SIM_SPILL_Z; ++z)
        {
            for (int x = 0; x < SIM_SPILL_X; ++x)
            {
                const int i = z * SIM_SPILL_X + x;
                if (x + 1 < SIM_SPILL_X)
                    edge(i, i + 1, c.slope, x == SIM_CLOTH_X - 2 ? c.lip : 0, 4);
                if (z + 1 < SIM_SPILL_Z)
                    edge(i, i + SIM_SPILL_X, 0, 0, 8);
            }
        }
        for (int i = 0; i < SIM_SPILL_X * SIM_SPILL_Z; ++i)
        {
            int& mass = s.grid[i];
            mass += delta[i];
            const int x = i % SIM_SPILL_X;
            if (c.towel && x >= SIM_CLOTH_X && x < SIM_CLOTH_X + SIM_WICK)
            {
                const int take = std::min(mass, c.capacity - s.cloth);
                s.cloth += take;
                s.wet[x - SIM_CLOTH_X] += take;
                s.floor_mg -= take;
                mass -= take;
            }
            const int row = i / SIM_SPILL_X;
            if (x == SIM_PAPER_X && row >= 2 && row < SIM_SPILL_Z - 2)
            {
                const int take = std::min({mass, c.paper_capacity - s.paper, c.wick / (SIM_SPILL_Z - 4) + 1});
                s.paper += take;
                s.floor_mg -= take;
                mass -= take;
                moving |= take > 0;
            }
        }
        // Alternate disjoint pairs so no transfer can cross two boundaries in one pass.
        for (int parity = 0; parity < 2; ++parity)
        {
            for (int i = parity; i + 1 < SIM_WICK; i += 2)
            {
                const int flow = std::clamp((s.wet[i] - s.wet[i + 1]) / 4, -c.wick, c.wick);
                s.wet[i] -= flow;
                s.wet[i + 1] += flow;
                moving |= flow != 0;
            }
        }
    }
};
} // namespace sim
