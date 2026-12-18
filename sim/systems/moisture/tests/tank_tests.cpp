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

TEST_CASE("a pan leaves the corners of its bounds clear for a ray and the falling stream")
{
    auto bundle = simtest::shippedContent();
    const std::string original = "[3.15, 0.936, 0.3]";
    for (auto& json : bundle.texts)
    {
        const auto at = json.find(original);
        if (at != std::string::npos)
            json.replace(at, original.size(), "[2.26, 0.0255, 0.647]");
    }
    simtest::Scene scene(bundle, "room");
    simtest::World room(sim_scene_world_desc(scene.ptr));
    auto* w = room.ptr;
    const float centre[] = {2.26f, 0.1f, 0.647f};
    const float corner[] = {2.17f, 0.1f, 0.557f};
    const float down[] = {0, -0.08f, 0};
    SimRayHit hit{};
    REQUIRE(sim_world_raycast(w, centre, down, SIM_NO_OBJECT, &hit));
    CHECK_FALSE(sim_world_raycast(w, corner, down, SIM_NO_OBJECT, &hit));
    REQUIRE(sim_tank_toggle(w, SIM_NO_OBJECT));
    sim_world_step(w);
    CHECK(sim_world_measure(w, "tank_leak_mg") > 0);
    CHECK(sim_world_measure(w, "tank_hit_mm") == 0);
    CHECK(sim_world_measure(w, "tank_pool_mg") == sim_world_measure(w, "tank_leak_mg"));
}

TEST_CASE("a pan under the tap catches only what fits and the floor retains the rest")
{
    auto bundle = simtest::shippedContent();
    const std::string original = "[3.15, 0.936, 0.3]";
    bool moved = false;
    for (auto& json : bundle.texts)
    {
        const auto at = json.find(original);
        if (at == std::string::npos)
            continue;
        json.replace(at, original.size(), "[2.17, 0.0255, 0.557]");
        const std::string fill = "\"contents_g\": 250.0";
        const auto start = json.find(fill, at);
        REQUIRE(start != std::string::npos);
        json.replace(start, fill.size(), "\"contents_g\": 1498.0");
        moved = true;
    }
    REQUIRE(moved);
    simtest::Scene scene(bundle, "room");
    simtest::World room(sim_scene_world_desc(scene.ptr));
    auto* w = room.ptr;
    auto m = [w](const char* key) { return sim_world_measure(w, key); };
    const auto water = m("water_mg");
    const auto energy = m("energy_mj") - m("boundary_mj");
    REQUIRE(sim_tank_toggle(w, SIM_NO_OBJECT));
    sim_world_step(w);
    const auto first = m("tank_leak_mg");
    REQUIRE(first > 0);
    REQUIRE(first < 2000);
    CHECK(m("holder:pan") == 1498000 + first);
    CHECK(m("tank_hit_mm") == doctest::Approx(50).epsilon(0.04));
    CHECK(m("tank_pool_mg") == 0);
    auto leaked = first;
    for (int i = 0; i < 12; ++i)
    {
        sim_world_step(w);
        leaked += m("tank_leak_mg");
    }
    CHECK(m("holder:pan") == 1500000);
    CHECK(m("tank_pool_mg") == leaked - 2000);
    int64_t cells[SIM_FILM_X * SIM_FILM_Z]{};
    CHECK_FALSE(sim_floor_read(nullptr, cells, std::size(cells)));
    CHECK_FALSE(sim_floor_read(w, nullptr, std::size(cells)));
    CHECK_FALSE(sim_floor_read(w, cells, std::size(cells) - 1));
    REQUIRE(sim_floor_read(w, cells, std::size(cells)));
    int64_t sum = 0;
    for (auto cell : cells)
    {
        CHECK(cell >= 0);
        sum += cell;
    }
    CHECK(sum == m("tank_pool_mg"));
    CHECK(m("floor_cells") > 1);
    REQUIRE(sim_tank_toggle(w, SIM_NO_OBJECT));
    auto* clone = sim_world_clone(w);
    REQUIRE(clone);
    for (int i = 0; i < 120; ++i)
    {
        sim_world_step(w);
        sim_world_step(clone);
        REQUIRE(sim_world_state_hash(w) == sim_world_state_hash(clone));
    }
    sim_world_destroy(clone);
    CHECK(m("floor_cells") > 1);
    CHECK(m("water_mg") + m("exported_mg") == water);
    CHECK(m("energy_mj") + m("exported_mj") - m("boundary_mj") == energy);
}
