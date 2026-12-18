#pragma once

#include "core/vec3.hpp"
#include "world/system.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sim
{
// A hob's switch is the only state it owns. The rest (position, size, power) is scene data.
struct HobUnit
{
    std::size_t placement = 0; // index into the scene's placements and WorldState::placedIds
    Vec3 half;                 // m, the hob's collision box half extents
    float powerW = 0.0f;
    float maxC = 0.0f;
    float reachM = 0.0f;
    float contactM = 0.0f;
    bool on = false;
};

class HobSystem final : public System
{
public:
    explicit HobSystem(std::vector<HobUnit> units) : m_units(std::move(units)) {}

    bool restoreFrom(const System& source) override;
    void step(WorldState& world) override;
    void hashState(Hasher& hasher) const override;

    // Index of the hob whose object id is `id`, or -1.
    int findHob(const WorldState& world, SimObjectId id) const;
    // 1 on, 0 off, -1 not a hob.
    int state(const WorldState& world, SimObjectId id) const;

private:
    std::vector<HobUnit> m_units;
};
} // namespace sim
