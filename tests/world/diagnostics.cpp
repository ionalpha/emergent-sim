#include "sim/rigid_bodies.h"
#include "sim/sim.h"
#include "support/world.hpp"

#include <doctest/doctest.h>

TEST_CASE("shake budget is shared and resets after a step")
{
    simtest::World w(sim_default_room_desc());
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
    simtest::World a(sim_default_room_desc());
    simtest::World b(sim_default_room_desc());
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
