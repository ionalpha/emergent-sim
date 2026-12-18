#pragma once

#include "core/hash.hpp"
#include "core/vec3.hpp"
#include "sim/sim.h"

#include <cstdint>
#include <vector>

namespace sim
{
// A request, made during a step, to shove an object some other system moves: a character walking
// into a crate asks for the crate to move away at its walking speed. The system that owns the
// object applies the pushes addressed to its objects when it steps, so a push is felt in the same
// step only if it was made by a system with an earlier phase. The world clears them after every
// step.
struct Push
{
    SimObjectId object = SIM_NO_OBJECT; // what to push
    SimObjectId by = SIM_NO_OBJECT;     // who pushes
    Vec3 point;                         // contact point
    Vec3 direction;                     // unit
    float speed = 0.0f;                 // m/s the pusher moves along `direction`
    float pusherMass = 0.0f;            // kg; a light pusher barely moves a heavy object
};

class PushQueue
{
public:
    void push(const Push& p) { m_pushes.push_back(p); }
    const std::vector<Push>& pending() const { return m_pushes; }
    void clear() { m_pushes.clear(); }

    void hashState(Hasher& h) const
    {
        h.value(static_cast<std::uint64_t>(m_pushes.size()));
        for (const Push& p : m_pushes)
        {
            h.value(p.object);
            h.value(p.by);
            h.value(p.point);
            h.value(p.direction);
            h.value(p.speed);
            h.value(p.pusherMass);
        }
    }

private:
    std::vector<Push> m_pushes;
};
} // namespace sim
