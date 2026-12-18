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
// Creates a world from a scene: the shared state, then one instance of every registered system.
// The scene must already be valid. Returns nullptr if a system refuses it or memory runs out.
// A clone is made by calling this with the source's scene.
SimWorld* createWorld(std::shared_ptr<const Scene> scene);

// The system of type T in `world`, or nullptr if the world is null or has no such system.
// A system's C API functions use this to reach their own state. Reaching another system's
// type would need its header, which the include guard forbids.
template <typename T>
T* findSystem(const SimWorld* world)
{
    if (!world)
        return nullptr;
    for (const auto& s : world->systems)
        if (auto* typed = dynamic_cast<T*>(s.get()))
            return typed;
    return nullptr;
}
} // namespace sim
