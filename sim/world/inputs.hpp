#pragma once

#include "core/hash.hpp"
#include "sim/sim.h"

#include <cstdint>
#include <vector>

namespace sim
{
// Everything that changes the world from outside arrives as an input, and every input names the
// actor it comes from: in co-op each player is a stream of inputs addressed to their character,
// and a spectator sends none. Inputs queued between two steps are all applied by the next step,
// in the order they were queued, and then cleared. Replaying the same inputs before the same
// steps reproduces the run.
//
// Each system's public header declares the typed C functions for its inputs; they validate the
// values and queue one of these. A system reads the kinds it understands and ignores the rest.
enum class InputKind : std::uint32_t
{
    TankValve = 6,     // moisture: toggle the outlet of the room aquarium
    Shake = 1,         // rigid_bodies: values[0] = strength
    CharacterMove = 2, // characters: values[0..1] = wish direction x, z; values[2] = yaw; flags = SIM_MOVE_*
    HeaterSwitch = 3,  // heater: values[0] = the heater's object id (exact below 2^24); flags = 1 on, 0 off
    DriveSwitch = 4,   // rigid_bodies: values[0] = the driven body's object id (exact below 2^24); flags = 1 on, 0 off
    PlugSeat = 5,      // rigid_bodies: values[0] = the plug's object id (exact below 2^24); flags = 1 seat, 0 pull out
    Grip = 6,          // rigid_bodies: world aim in values[0..2], SIM_GRIP_* in flags
};

struct Input
{
    SimObjectId actor = SIM_NO_OBJECT; // who acts; SIM_NO_OBJECT for the world itself (scripts, tests)
    InputKind kind = InputKind::Shake;
    std::uint32_t flags = 0;
    float values[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

class InputQueue
{
public:
    void push(const Input& input) { m_inputs.push_back(input); }
    const std::vector<Input>& pending() const { return m_inputs; }
    void clear() { m_inputs.clear(); }

    void hashState(Hasher& h) const
    {
        h.value(static_cast<std::uint64_t>(m_inputs.size()));
        for (const Input& in : m_inputs)
        {
            h.value(in.actor);
            h.value(in.kind);
            h.value(in.flags);
            h.value(in.values);
        }
    }

private:
    std::vector<Input> m_inputs;
};
} // namespace sim
