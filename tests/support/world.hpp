#pragma once

#include "sim/sim.h"

namespace simtest
{
// Owns a SimWorld for the length of a test. ptr is null if the description was rejected.
struct World
{
    explicit World(const SimWorldDesc& d) : ptr(sim_world_create(&d)) {}
    ~World() { sim_world_destroy(ptr); }
    World(const World&) = delete;
    World& operator=(const World&) = delete;
    SimWorld* ptr;
};
} // namespace simtest
