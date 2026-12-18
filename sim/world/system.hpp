#pragma once

#include "core/hash.hpp"
#include "sim/sim.h"
#include "world/inputs.hpp"
#include "world/objects.hpp"
#include "world/pushes.hpp"
#include "world/queries.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>

namespace sim
{
// The state every system can see. Systems never include each other; whatever one system needs
// from another goes through here.
struct WorldState
{
    SimWorldDesc desc{};
    std::uint64_t steps = 0;
    ObjectTable objects;
    InputQueue inputs;
    PushQueue pushes; // made and applied within one step
    // Set by the one system that answers collision queries; null if no such system is built.
    const CollisionQueries* collision = nullptr;
};

// One aspect of the simulation (heat, rigid bodies, characters, ...). A system owns its private
// state outright and shares through WorldState: the objects it owns, the queries it answers.
// The world steps every system once per step, in registry order.
class System
{
public:
    virtual ~System() = default;

    // Copy private state into a fresh instance from the same registry slot and scene.
    // Keep pointers to the destination world and its services.
    virtual bool restoreFrom(const System& source) = 0;

    // Advances this system by one fixed step. Pending inputs are readable until every system
    // has stepped.
    virtual void step(WorldState& world) = 0;

    // Feeds every byte of private state that can affect a later step into `hasher`. Objects and
    // inputs are hashed by the world. Two worlds whose systems hash equal must step identically.
    virtual void hashState(Hasher& hasher) const = 0;
};

struct SystemContext
{
    const SimWorldDesc& desc;
    WorldState& world;
    SystemId id; // this system's owner id for the object table
};

// Returns nullptr if the description is invalid for this system; world creation then fails.
using SystemFactory = std::unique_ptr<System> (*)(SystemContext& context);

struct SystemInfo
{
    const char* name;
    int phase;
    SystemFactory create;
};

// Generated from every sim/systems/*/system.cmake, sorted by phase then name, ending with a
// null row. Each system defines sim::createSystem_<name>.
extern const SystemInfo kSystemRegistry[];
extern const std::size_t kSystemRegistryCount;
} // namespace sim
