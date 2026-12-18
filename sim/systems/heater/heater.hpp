#pragma once

#include "core/vec3.hpp"
#include "world/system.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sim
{
// What a heater needs at step time, copied from its prop's `heater` block. Its on/off state is
// not here: it lives in WorldState::heaterOn so the heat system can read it.
struct HeaterUnit
{
    std::size_t placement = 0; // index into the scene's placements and WorldState::placedIds
    Vec3 half;                 // m, the heater's collision box half extents
    bool resting = false;      // warms what rests on it; false: warms the air (the heat system delivers that)
    bool switched = false;
    float powerW = 0.0f;
    float maxC = 0.0f;
    bool limited = false;
    float reachM = 0.0f;
    float contactM = 0.0f;
};

class HeaterSystem final : public System
{
public:
    HeaterSystem(std::vector<HeaterUnit> units, WorldState* world) : m_units(std::move(units)), m_world(world) {}

    bool restoreFrom(const System& source) override;
    void step(WorldState& world) override;
    void hashState(Hasher& hasher) const override;

    // Index of the heater whose object id is `id`, or -1.
    int findHeater(const WorldState& world, SimObjectId id) const;
    // True if the heater at `index` has a switch.
    bool hasSwitch(int index) const { return m_units[static_cast<std::size_t>(index)].switched; }
    // 1 on, 0 off, -1 not a heater.
    int state(const WorldState& world, SimObjectId id) const;

private:
    std::vector<HeaterUnit> m_units;
    WorldState* m_world = nullptr; // the world this system steps in; rebound by step
};
} // namespace sim
