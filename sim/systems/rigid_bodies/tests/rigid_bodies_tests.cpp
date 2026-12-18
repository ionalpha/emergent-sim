#include "sim/rigid_bodies.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <limits>

using simtest::World;

namespace
{
SimObjectInfo infoAt(const World& w, int32_t i)
{
    SimObjectInfo info{};
    REQUIRE(sim_world_object_info(w.ptr, i, &info) == 1);
    return info;
}
} // namespace

TEST_CASE("loose bodies settle inside the room")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    for (int i = 0; i < 600; ++i)
        sim_world_step(w.ptr);
    const float width = desc.cells_x * desc.cell_size;
    const float height = desc.cells_y * desc.cell_size;
    const float depth = desc.cells_z * desc.cell_size;

    int dynamicBodies = 0;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        const SimObjectInfo info = infoAt(w, i);
        if (info.is_static)
            continue;
        ++dynamicBodies;
        float pos[3];
        float rot[4];
        REQUIRE(sim_world_object_pose(w.ptr, i, pos, rot) == 1);
        INFO("object ", info.id, " kind ", info.kind, " at ", pos[0], ", ", pos[1], ", ", pos[2]);
        CHECK(pos[0] > 0.0f);
        CHECK(pos[0] < width);
        CHECK(pos[1] > 0.0f);
        CHECK(pos[1] < height);
        CHECK(pos[2] > 0.0f);
        CHECK(pos[2] < depth);
    }
    CHECK(dynamicBodies == 9); // towel, photograph, six crates, pan
}

TEST_CASE("the radiator sits on the heat source cell")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    int radiators = 0;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        if (infoAt(w, i).kind != SIM_OBJECT_RADIATOR)
            continue;
        ++radiators;
        float pos[3];
        float rot[4];
        REQUIRE(sim_world_object_pose(w.ptr, i, pos, rot) == 1);
        CHECK(int(pos[0] / desc.cell_size) == desc.source_x);
        CHECK(int(pos[1] / desc.cell_size) == desc.source_y);
        CHECK(int(pos[2] / desc.cell_size) == desc.source_z);
    }
    CHECK(radiators == 1);
}

TEST_CASE("a ray down from the ceiling hits the floor")
{
    World w(simtest::roomDesc());
    const float origin[3] = {0.5f, 2.3f, 2.5f};
    const float down[3] = {0.0f, -3.0f, 0.0f};
    SimRayHit hit{};
    REQUIRE(sim_world_raycast(w.ptr, origin, down, SIM_NO_OBJECT, &hit) == 1);
    CHECK(hit.position[1] == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(hit.normal[1] == doctest::Approx(1.0f).epsilon(0.001));
    const int32_t floor = sim_world_object_index(w.ptr, hit.object);
    REQUIRE(floor >= 0);
    CHECK(infoAt(w, floor).kind == SIM_OBJECT_ROOM);

    // Ignoring the floor, the same ray passes out of the room.
    CHECK(sim_world_raycast(w.ptr, origin, down, hit.object, &hit) == 0);
}

TEST_CASE("shake inputs are validated")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 2.0f) == 1);
    CHECK(sim_world_input_shake(w.ptr, 1, 2.0f) == 1); // any existing object may act
    CHECK(sim_world_input_shake(w.ptr, 9999, 2.0f) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, -1.0f) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, SIM_SHAKE_MAX_STRENGTH + 1.0f) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, std::numeric_limits<float>::quiet_NaN()) == 0);
    CHECK(sim_world_input_shake(nullptr, SIM_NO_OBJECT, 1.0f) == 0);
}

TEST_CASE("a queued shake is part of the state hash before it is applied")
{
    World a(simtest::roomDesc());
    World b(simtest::roomDesc());
    REQUIRE(a.ptr != nullptr);
    REQUIRE(b.ptr != nullptr);
    sim_world_input_shake(a.ptr, SIM_NO_OBJECT, 2.0f);
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
}
