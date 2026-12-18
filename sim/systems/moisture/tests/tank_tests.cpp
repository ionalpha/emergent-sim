#include "sim/moisture.h"
#include "support/content.hpp"
#include "support/world.hpp"
#include <doctest/doctest.h>

TEST_CASE("aquarium loses head as it drains and keeps water and heat")
{
    simtest::World room(simtest::roomDesc());
    auto* w = room.ptr;
    auto m = [w](const char* key) { return sim_world_measure(w, key); };
    REQUIRE(m("tank_um") == 208000);
    CHECK(m("tank_pa") == 2040);
    const auto water = m("water_mg");
    const auto balance = m("energy_mj") - m("boundary_mj");
    CHECK_FALSE(sim_tank_toggle(nullptr, SIM_NO_OBJECT));
    CHECK_FALSE(sim_tank_toggle(w, 999999));
    REQUIRE(sim_tank_toggle(w, SIM_NO_OBJECT));
    auto* clone = sim_world_clone(w);
    REQUIRE(clone);
    sim_world_step(w);
    sim_world_step(clone);
    CHECK(sim_world_state_hash(w) == sim_world_state_hash(clone));
    sim_world_destroy(clone);
    const auto first = m("tank_leak_mg");
    const auto liquid = m("holder:aquarium") + m("tank_pool_mg");
    REQUIRE(first > 0);
    for (int i = 0; i < 600; ++i)
        sim_world_step(w);
    CHECK(m("tank_pool_mg") > first);
    CHECK(m("holder:aquarium") + m("tank_pool_mg") < liquid);
    CHECK(m("tank_leak_mg") < first);
    CHECK(m("tank_oxygen_ug_l") > 6500);
    CHECK(m("tank_pa") < 2040);
    REQUIRE(sim_tank_toggle(w, SIM_NO_OBJECT));
    sim_world_step(w);
    CHECK(m("tank_leak_mg") == 0);
    CHECK(m("water_mg") + m("exported_mg") == water);
    CHECK(m("energy_mj") + m("exported_mj") - m("boundary_mj") == balance);
}
