// Tests of the world as a whole: things no single system can show on its own.

#include "sim/rigid_bodies.h"
#include "sim/characters.h"
#include "sim/sim.h"

#include "support/world.hpp"

#include <doctest/doctest.h>

#include <set>
#include <vector>

using simtest::World;

namespace
{
// Drives a world through a fixed script: a player walks a loop, jumps, and shakes the room.
void scriptedStep(World& w, SimObjectId player, int step)
{
    if (step == 0)
        return;
    const int leg = (step / 60) % 4;
    const float dirs[4][2] = {{1, 0}, {0, -1}, {-1, 0}, {0, 1}};
    SimCharacterInput in{dirs[leg][0], dirs[leg][1], 0.25f * static_cast<float>(leg), 0};
    if (step % 97 == 0)
        in.flags |= SIM_MOVE_JUMP;
    if (step % 150 < 40)
        in.flags |= SIM_MOVE_SPRINT;
    REQUIRE(sim_world_input_character(w.ptr, player, &in) == 1);
    if (step == 120 || step == 250)
        REQUIRE(sim_world_input_shake(w.ptr, player, 3.0f) == 1);
}
} // namespace

TEST_CASE("same inputs give the same state at every step")
{
    const SimWorldDesc desc = sim_default_room_desc();
    World a(desc);
    World b(desc);
    REQUIRE(a.ptr != nullptr);
    REQUIRE(b.ptr != nullptr);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    const SimObjectId pa = sim_world_add_character(a.ptr, spawn);
    const SimObjectId pb = sim_world_add_character(b.ptr, spawn);
    REQUIRE(pa == pb);
    for (int i = 0; i < 400; ++i)
    {
        scriptedStep(a, pa, i);
        scriptedStep(b, pb, i);
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
        INFO("step ", i);
        REQUIRE(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    }
}

TEST_CASE("different inputs give different states")
{
    const SimWorldDesc desc = sim_default_room_desc();
    World a(desc);
    World b(desc);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    const SimObjectId pa = sim_world_add_character(a.ptr, spawn);
    sim_world_add_character(b.ptr, spawn);
    for (int i = 0; i < 30; ++i)
    {
        const SimCharacterInput in{1.0f, 0.0f, 0.0f, 0};
        sim_world_input_character(a.ptr, pa, &in);
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
    }
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
}

TEST_CASE("object ids are unique, start at 1, and resolve to their index")
{
    World w(sim_default_room_desc());
    REQUIRE(w.ptr != nullptr);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    sim_world_add_character(w.ptr, spawn);
    std::set<SimObjectId> ids;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        SimObjectInfo info{};
        REQUIRE(sim_world_object_info(w.ptr, i, &info) == 1);
        CHECK(info.id >= 1);
        CHECK(sim_world_object_index(w.ptr, info.id) == i);
        ids.insert(info.id);
    }
    CHECK(ids.size() == static_cast<size_t>(sim_world_object_count(w.ptr)));
    CHECK(sim_world_object_index(w.ptr, SIM_NO_OBJECT) == -1);
}

TEST_CASE("object reads refuse bad arguments and write nothing")
{
    World w(sim_default_room_desc());
    REQUIRE(w.ptr != nullptr);
    const int32_t n = sim_world_object_count(w.ptr);
    SimObjectInfo info{};
    float pos[3] = {7, 7, 7};
    float rot[4] = {7, 7, 7, 7};
    CHECK(sim_world_object_info(w.ptr, -1, &info) == 0);
    CHECK(sim_world_object_info(w.ptr, n, &info) == 0);
    CHECK(sim_world_object_info(w.ptr, 0, nullptr) == 0);
    CHECK(sim_world_object_pose(w.ptr, n, pos, rot) == 0);
    CHECK(pos[0] == 7.0f);
    CHECK(sim_world_object_count(nullptr) == 0);
    CHECK(sim_world_object_index(nullptr, 1) == -1);
    SimRayHit hit{};
    const float o[3] = {0, 0, 0};
    CHECK(sim_world_raycast(nullptr, o, o, SIM_NO_OBJECT, &hit) == 0);
}

TEST_CASE("invalid room descriptions are rejected")
{
    SimWorldDesc d = sim_default_room_desc();
    d.cells_x = 0;
    CHECK(World(d).ptr == nullptr);
    d = sim_default_room_desc();
    d.cells_y = 513;
    CHECK(World(d).ptr == nullptr);
    d = sim_default_room_desc();
    d.cell_size = 0.0f;
    CHECK(World(d).ptr == nullptr);
    CHECK(sim_world_create(nullptr) == nullptr);
}

// Hosts blend between the previous and current pose to draw smoothly above 60 Hz. The previous
// pose must be exactly the pose the step started from, for every object.
TEST_CASE("previous pose is the pose before the last step")
{
    World w(sim_default_room_desc());
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 5.0f) == 1);
    const int count = sim_world_object_count(w.ptr);
    REQUIRE(count > 0);

    struct Pose
    {
        float p[3];
        float r[4];
    };
    for (int step = 0; step < 30; ++step)
    {
        std::vector<Pose> before(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i)
            REQUIRE(sim_world_object_pose(w.ptr, i, before[i].p, before[i].r) == 1);
        sim_world_step(w.ptr);
        for (int i = 0; i < count; ++i)
        {
            Pose prev{};
            REQUIRE(sim_world_object_previous_pose(w.ptr, i, prev.p, prev.r) == 1);
            for (int k = 0; k < 3; ++k)
                CHECK(prev.p[k] == before[i].p[k]);
            for (int k = 0; k < 4; ++k)
                CHECK(prev.r[k] == before[i].r[k]);
        }
    }

    float p[3], r[4];
    CHECK(sim_world_object_previous_pose(w.ptr, count, p, r) == 0);
    CHECK(sim_world_object_previous_pose(nullptr, 0, p, r) == 0);
}
