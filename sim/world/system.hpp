#pragma once

#include "core/hash.hpp"
#include "scene/scene.hpp"
#include "sim/sim.h"
#include "world/inputs.hpp"
#include "world/objects.hpp"
#include "world/pushes.hpp"
#include "world/queries.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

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
    // Ids of the props the world was created from, indexed by Object::prop - 1. Hosts use them to
    // find a mesh (sim_world_object_prop); no step reads them.
    std::vector<std::string> propIds;
};

// One aspect of the simulation (heat, rigid bodies, characters, ...). A system owns its private
// state outright and shares through WorldState: the objects it owns, the queries it answers.
// The world steps every system once per step, in registry order.
class System
{
public:
    virtual ~System() = default;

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
    // The scene the world is created from, or null for a bare grid. Valid only while the system
    // is created: copy what you need, never keep the pointer.
    const scene::Scene* scene;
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
