#include "sim/characters.h"
#include "sim/rigid_bodies.h"

#include <memory>
#include <set>
#include <string>
#include "sim/sim.h"
#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

TEST_CASE("native snapshot resumes contact and queued inputs for 600 steps")
{
    simtest::World w(simtest::bareRoomDesc());
    REQUIRE(w.ptr != nullptr);
    const float feet[3] = {2.0f, 0.05f, 2.0f};
    const auto id = sim_world_add_character(w.ptr, feet);
    REQUIRE(id != SIM_NO_OBJECT);
    for (int step = 0; step < 90; ++step)
        sim_world_step(w.ptr);
    REQUIRE(sim_world_input_shake(w.ptr, id, 2.0f) == 1);
    CHECK(sim_world_clone(nullptr) == nullptr);
    const auto before = sim_world_state_hash(w.ptr);
    std::unique_ptr<SimWorld, decltype(&sim_world_destroy)> copy(sim_world_clone(w.ptr), sim_world_destroy);
    REQUIRE(sim_world_step_count(copy.get()) == 90);
    REQUIRE(sim_world_state_hash(copy.get()) == before);
    for (int step = 0; step < 600; ++step)
    {
        INFO("step ", step);
        if (step == 100)
        {
            const SimCharacterInput move{1.0f, 0.0f, 0.0f, SIM_MOVE_JUMP};
            REQUIRE(sim_world_input_character(w.ptr, id, &move) == 1);
            CHECK(sim_world_state_hash(copy.get()) != sim_world_state_hash(w.ptr));
            REQUIRE(sim_world_input_character(copy.get(), id, &move) == 1);
        }
        sim_world_step(w.ptr);
        sim_world_step(copy.get());
        REQUIRE(sim_world_state_hash(copy.get()) == sim_world_state_hash(w.ptr));
    }
    CHECK(sim_world_step_count(copy.get()) == 690);
}

TEST_CASE("scene validation accepts a documented latent heat override")
{
    constexpr char scene[] = R"({"id":"air","grid":{"cells":[4,4,4],"cell_size_m":0.25},)"
                             R"("air":{"latent_mj_per_mg":2000},"materials":[],"props":[]})";
    char error[128]{};
    const int valid = sim_scene_validate(scene, sizeof(scene) - 1, error, sizeof(error));
    INFO(error);
    CHECK(valid == 1);
}

TEST_CASE("scene validation rejects a grid the heat system would refuse")
{
    constexpr char scene[] = R"({"id":"large","grid":{"cells":[1,1,1],"cell_size_m":10},"materials":[],"props":[]})";
    char error[128]{};
    CHECK(sim_scene_validate(scene, sizeof(scene) - 1, error, sizeof(error)) == 0);
    CHECK(std::string(error).find("grid.cell_size_m") == 0);
}

TEST_CASE("registered names expose each system once and stop at the end")
{
    simtest::World w(simtest::bareRoomDesc());
    std::set<std::string> names;
    while (const char* name = sim_world_system_name(w.ptr, names.size()))
        REQUIRE(names.insert(name).second);
    CHECK(names.count("heat") == 1);
    CHECK(names.count("characters") == 1);
    CHECK(names.count("rigid_bodies") == 1);
    CHECK(sim_world_system_name(nullptr, 0) == nullptr);
    CHECK(sim_world_system_name(w.ptr, SIZE_MAX) == nullptr);
}

TEST_CASE("shake budget is shared and resets after a step")
{
    simtest::World w(simtest::bareRoomDesc());
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 12.0f) == 1);
    const auto before = sim_world_state_hash(w.ptr);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 9.0f) == 0);
    CHECK(sim_world_state_hash(w.ptr) == before);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 8.0f) == 1);
    sim_world_step(w.ptr);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 20.0f) == 1);
}

TEST_CASE("diagnostic hashes isolate a shake from heat without changing the world")
{
    simtest::World a(simtest::roomDesc());
    simtest::World b(simtest::roomDesc());
    REQUIRE(sim_world_input_shake(a.ptr, SIM_NO_OBJECT, 6.0f) == 1);
    sim_world_step(a.ptr);
    sim_world_step(b.ptr);
    const auto before = sim_world_state_hash(a.ptr);
    CHECK(sim_world_system_hash(a.ptr, "heat") != 0);
    CHECK(sim_world_system_hash(a.ptr, "heat") == sim_world_system_hash(b.ptr, "heat"));
    CHECK(sim_world_system_hash(a.ptr, "rigid_bodies") != sim_world_system_hash(b.ptr, "rigid_bodies"));
    CHECK(sim_world_system_hash(nullptr, "heat") == 0);
    CHECK(sim_world_system_hash(a.ptr, nullptr) == 0);
    CHECK(sim_world_system_hash(a.ptr, "missing") == 0);
    CHECK(sim_world_state_hash(a.ptr) == before);
}
