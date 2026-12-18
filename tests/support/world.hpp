#pragma once

#include "sim/sim.h"

namespace simtest
{
// A bare 4 x 2.5 x 3 m grid with a radiator cell against the back wall and no objects: the
// smallest room a heat or diagnostics test needs, with nothing from content/ in it.
inline SimWorldDesc bareRoomDesc()
{
    SimWorldDesc d{};
    d.cells_x = 16;
    d.cells_y = 10;
    d.cells_z = 12;
    d.cell_size = 0.25f;
    d.ambient_heat = 16 * SIM_FIXED_ONE;
    d.conductivity = 1;
    d.divisor = 8;
    d.source_x = 3;
    d.source_y = 1;
    d.source_z = 0;
    d.source_amount = SIM_FIXED_ONE / 2;
    d.gravity[1] = -9.81f;
    return d;
}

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
