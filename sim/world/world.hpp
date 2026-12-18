#pragma once

#include "sim/sim.h"
#include "world/system.hpp"

#include <memory>
#include <vector>

// The opaque world behind the C API: the shared state and one instance of every registered
// system, in step order.
struct SimWorld
{
    sim::WorldState state;
    std::uint64_t sceneHash = 0; // hash of the scene the world was created from; 0 for a bare grid
    std::vector<std::unique_ptr<sim::System>> systems;
};

namespace sim
{
// Creates a world from the two halves of a scene: `scene` (water, air, materials; never null) and
// `content` (placed props and shell the bodies are built from; null for a bare grid). The shared
// state is made first, then one instance of every registered system. Both must already be valid.
// Returns nullptr if a system refuses them or memory runs out. A clone is made by calling this
// with the source's two pointers.
SimWorld* createWorld(std::shared_ptr<const Scene> scene, std::shared_ptr<const scene::Scene> content);

// The system of type T in `world`, or nullptr if the world is null or has no such system.
// A system's C API functions use this to reach their own state. Reaching another system's
// type would need its header, which the include guard forbids.
template <typename T>
const T* findSystem(const SimWorld* world)
{
    if (!world)
        return nullptr;
    for (const auto& s : world->systems)
        if (auto* typed = dynamic_cast<const T*>(s.get()))
            return typed;
    return nullptr;
}

// Public commands stop at the first fault. Reads still expose the failed frame for diagnostics.
template <typename T>
T* findWritableSystem(SimWorld* world)
{
    // The caller supplies a mutable world, so its system is mutable too.
    return sim_world_ok(world) ? const_cast<T*>(findSystem<T>(world)) : nullptr;
}
} // namespace sim
