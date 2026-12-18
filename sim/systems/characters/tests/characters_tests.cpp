#include "sim/characters.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>
#include <vector>

using simtest::World;

namespace
{
SimCharacterState stateOf(const World& w, SimObjectId id)
{
    SimCharacterState s{};
    REQUIRE(sim_world_character_state(w.ptr, id, &s) == 1);
    return s;
}

void walk(World& w, SimObjectId id, float x, float z, int steps, uint32_t flags = 0)
{
    for (int i = 0; i < steps; ++i)
    {
        const SimCharacterInput in{x, z, 0.0f, flags};
        REQUIRE(sim_world_input_character(w.ptr, id, &in) == 1);
        sim_world_step(w.ptr);
    }
}

const float kSpawn[3] = {1.0f, 0.05f, 2.4f}; // open floor, clear of the falling crates
} // namespace

TEST_CASE("a character lands on the floor and stands there")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId id = sim_world_add_character(w.ptr, kSpawn);
    REQUIRE(id != SIM_NO_OBJECT);
    for (int i = 0; i < 60; ++i)
        sim_world_step(w.ptr);
    const SimCharacterState s = stateOf(w, id);
    CHECK(s.grounded == 1);
    CHECK(std::fabs(s.feet[1]) < 0.03f);
    CHECK(std::fabs(s.velocity[1]) < 0.2f);
}

TEST_CASE("the character is an object with a capsule shape")
{
    World w(simtest::roomDesc());
    const SimObjectId id = sim_world_add_character(w.ptr, kSpawn);
    const int32_t index = sim_world_object_index(w.ptr, id);
    REQUIRE(index >= 0);
    SimObjectInfo info{};
    REQUIRE(sim_world_object_info(w.ptr, index, &info) == 1);
    CHECK(info.kind == SIM_OBJECT_CHARACTER);
    CHECK(info.shape == SIM_SHAPE_CAPSULE);
    CHECK(info.extents[0] == doctest::Approx(SIM_CHARACTER_RADIUS));
    CHECK(info.extents[0] * 2.0f + info.extents[1] * 2.0f == doctest::Approx(SIM_CHARACTER_HEIGHT));
}

TEST_CASE("walking moves the character and the wall stops it")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    const SimObjectId id = sim_world_add_character(w.ptr, kSpawn);
    walk(w, id, 0.0f, 0.0f, 30); // land first

    walk(w, id, 1.0f, 0.0f, 30); // half a second toward +X
    const SimCharacterState moved = stateOf(w, id);
    CHECK(moved.feet[0] > kSpawn[0] + 0.8f);

    walk(w, id, 1.0f, 0.0f, 240); // long enough to reach the +X wall
    const SimCharacterState atWall = stateOf(w, id);
    const float wallX = desc.cells_x * desc.cell_size;
    CHECK(atWall.feet[0] <= wallX - SIM_CHARACTER_RADIUS + 0.001f);
    CHECK(atWall.feet[0] > wallX - SIM_CHARACTER_RADIUS - 0.05f);
    CHECK(atWall.grounded == 1);
}

TEST_CASE("a character with no input stops")
{
    World w(simtest::roomDesc());
    const SimObjectId id = sim_world_add_character(w.ptr, kSpawn);
    walk(w, id, 0.0f, -1.0f, 30);
    for (int i = 0; i < 30; ++i)
        sim_world_step(w.ptr);
    const SimCharacterState s = stateOf(w, id);
    CHECK(std::fabs(s.velocity[0]) < 1e-4f);
    CHECK(std::fabs(s.velocity[2]) < 1e-4f);
}

TEST_CASE("jumping leaves the floor and lands again")
{
    World w(simtest::roomDesc());
    const SimObjectId id = sim_world_add_character(w.ptr, kSpawn);
    walk(w, id, 0.0f, 0.0f, 30);
    REQUIRE(stateOf(w, id).grounded == 1);

    walk(w, id, 0.0f, 0.0f, 1, SIM_MOVE_JUMP);
    float highest = 0.0f;
    for (int i = 0; i < 90; ++i)
    {
        sim_world_step(w.ptr);
        highest = std::max(highest, stateOf(w, id).feet[1]);
    }
    CHECK(highest > 0.6f);
    CHECK(highest < 1.2f);
    CHECK(stateOf(w, id).grounded == 1);
}

TEST_CASE("walking into a crate pushes it")
{
    World w(simtest::roomDesc());
    for (int i = 0; i < 180; ++i) // let the crates fall and settle
        sim_world_step(w.ptr);

    // The lowest crate starts at x 1.6, z 1.4. Stand in line with it on the -X side.
    std::vector<float> crateXBefore;
    std::vector<int32_t> crates;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        SimObjectInfo info{};
        sim_world_object_info(w.ptr, i, &info);
        if (std::string(sim_world_object_prop(w.ptr, i)) != "crate")
            continue;
        float p[3], q[4];
        sim_world_object_pose(w.ptr, i, p, q);
        crates.push_back(i);
        crateXBefore.push_back(p[0]);
    }
    REQUIRE(crates.size() == 6);

    const float feet[3] = {0.5f, 0.02f, 1.45f};
    const SimObjectId id = sim_world_add_character(w.ptr, feet);
    walk(w, id, 1.0f, 0.0f, 120);

    float mostMoved = 0.0f;
    for (size_t k = 0; k < crates.size(); ++k)
    {
        float p[3], q[4];
        sim_world_object_pose(w.ptr, crates[k], p, q);
        mostMoved = std::max(mostMoved, p[0] - crateXBefore[k]);
    }
    CHECK(mostMoved > 0.2f);
}

TEST_CASE("character inputs are validated")
{
    World w(simtest::roomDesc());
    const SimObjectId id = sim_world_add_character(w.ptr, kSpawn);
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();

    SimCharacterInput bad{nan, 0.0f, 0.0f, 0};
    CHECK(sim_world_input_character(w.ptr, id, &bad) == 0);
    bad = {0.0f, inf, 0.0f, 0};
    CHECK(sim_world_input_character(w.ptr, id, &bad) == 0);
    bad = {0.0f, 0.0f, nan, 0};
    CHECK(sim_world_input_character(w.ptr, id, &bad) == 0);
    bad = {0.0f, 0.0f, 0.0f, 0x80u};
    CHECK(sim_world_input_character(w.ptr, id, &bad) == 0);

    const SimCharacterInput ok{0.0f, 0.0f, 0.0f, 0};
    CHECK(sim_world_input_character(w.ptr, SIM_NO_OBJECT, &ok) == 0);
    CHECK(sim_world_input_character(w.ptr, 1, &ok) == 0); // object 1 is the floor
    CHECK(sim_world_input_character(w.ptr, id + 100, &ok) == 0);
    CHECK(sim_world_input_character(w.ptr, id, nullptr) == 0);
    CHECK(sim_world_input_character(nullptr, id, &ok) == 0);

    const float badFeet[3] = {nan, 0.0f, 0.0f};
    CHECK(sim_world_add_character(w.ptr, badFeet) == SIM_NO_OBJECT);
    CHECK(sim_world_add_character(w.ptr, nullptr) == SIM_NO_OBJECT);

    SimCharacterState s{};
    CHECK(sim_world_character_state(w.ptr, 1, &s) == 0);
    CHECK(sim_world_character_state(nullptr, id, &s) == 0);
}

TEST_CASE("a move longer than 1 is walked at normal speed")
{
    World a(simtest::roomDesc());
    World b(simtest::roomDesc());
    const SimObjectId ia = sim_world_add_character(a.ptr, kSpawn);
    const SimObjectId ib = sim_world_add_character(b.ptr, kSpawn);
    walk(a, ia, 10.0f, 0.0f, 20);
    walk(b, ib, 1.0f, 0.0f, 20);
    CHECK(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
}
