#include "sim/characters.h"
#include "sim/heater.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <string>

using simtest::World;

namespace
{
SimObjectId idOfProp(const World& w, const char* prop)
{
    const int32_t n = sim_world_object_count(w.ptr);
    for (int32_t i = 0; i < n; ++i)
    {
        const char* p = sim_world_object_prop(w.ptr, i);
        SimObjectInfo info{};
        if (p && std::strcmp(p, prop) == 0 && sim_world_object_info(w.ptr, i, &info))
            return info.id;
    }
    return SIM_NO_OBJECT;
}

const float kNearHob[3] = {3.15f, 0.05f, 1.2f}; // in front of the counter, inside the hob's reach
const float kFarAway[3] = {0.5f, 0.05f, 2.6f};  // across the room

// The pan: 0.2 m x 0.2 m x 0.015 m of aluminium (2700 kg/m3, 897 J/(kg K)) heated by 1500 W.
constexpr double kPanCapacityJPerK = 0.2 * 0.2 * 0.015 * 2700.0 * 897.0; // 1453.14
constexpr double kHobPowerW = 1500.0;
constexpr double kAluminiumCouplingWM2K = 10.0; // content/materials/aluminium/material.json

double panC(const World& w)
{
    return static_cast<double>(sim_world_measure(w.ptr, "temperature_mc:pan")) / 1000.0;
}

void steps(World& w, int n)
{
    for (int i = 0; i < n; ++i)
        sim_world_step(w.ptr);
}
} // namespace

TEST_CASE("the room has a hob and it starts off")
{
    World w(simtest::dryRoomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId hob = idOfProp(w, "hob");
    REQUIRE(hob != SIM_NO_OBJECT);
    CHECK(sim_world_heater_state(w.ptr, hob) == 0);
    CHECK(sim_world_heater_state(w.ptr, idOfProp(w, "pan")) == -1);
    CHECK(sim_world_heater_state(nullptr, hob) == -1);
}

TEST_CASE("a switched-on hob warms the pan by power times time over heat capacity")
{
    World on(simtest::dryRoomDesc());
    World off(simtest::dryRoomDesc());
    REQUIRE(on.ptr != nullptr);
    REQUIRE(off.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(on.ptr, kNearHob);
    const SimObjectId cookOff = sim_world_add_character(off.ptr, kNearHob);
    const SimObjectId hob = idOfProp(on, "hob");
    REQUIRE(sim_world_input_heater(on.ptr, cook, hob, 1) == 1);
    sim_world_step(on.ptr);
    sim_world_step(off.ptr);
    CHECK(sim_world_heater_state(on.ptr, hob) == 1);
    CHECK(sim_world_heater_state(off.ptr, idOfProp(off, "hob")) == 0);
    (void)cookOff;

    const double start = panC(on);
    const int n = 120; // two seconds
    steps(on, n);
    steps(off, n);

    // Hand worked. Each step adds q = P / 60 / C kelvin. The pan hands the air r of its excess
    // per step, where r = h A / 60 / C (h = the aluminium's air coupling, A = the pan's surface),
    // so after m heated steps the excess is (q / r) (1 - (1 - r)^m). With no loss it is P t / C.
    const double q = kHobPowerW / 60.0 / kPanCapacityJPerK;
    const double area = 2.0 * (0.2 * 0.2 + 2.0 * 0.2 * 0.015);
    const double r = kAluminiumCouplingWM2K * area / 60.0 / kPanCapacityJPerK;
    const int heated = n + 1;
    const double expected = q / r * (1.0 - std::pow(1.0 - r, heated));
    const double lossless = kHobPowerW * (heated / 60.0) / kPanCapacityJPerK;
    const double measured = panC(on) - panC(off);
    INFO("start " << start << " C, measured rise " << measured << " K, hand worked " << expected
                  << " K (" << lossless << " K with no loss to the air)");
    CHECK(measured > expected * 0.99);
    CHECK(measured < expected * 1.01);
}

TEST_CASE("the pan only warms while the hob is on, and switching off stops the heat")
{
    World w(simtest::dryRoomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kNearHob);
    const SimObjectId hob = idOfProp(w, "hob");
    steps(w, 30);
    const auto energy = sim_world_measure(w.ptr, "energy_mj") - sim_world_measure(w.ptr, "boundary_mj");
    CHECK(sim_world_heater_state(w.ptr, hob) == 0);

    REQUIRE(sim_world_input_heater(w.ptr, cook, hob, 1) == 1);
    steps(w, 30);
    const double warm = panC(w);
    REQUIRE(sim_world_input_heater(w.ptr, cook, hob, 0) == 1);
    sim_world_step(w.ptr);
    CHECK(sim_world_heater_state(w.ptr, hob) == 0);
    const double afterOff = panC(w);
    steps(w, 60);
    // Off again: the pan only cools toward the air.
    CHECK(panC(w) <= afterOff);
    CHECK(warm > 16.0);
    // Energy in the room less what crossed the boundary stays what it was: nothing is created.
    CHECK(sim_world_measure(w.ptr, "energy_mj") - sim_world_measure(w.ptr, "boundary_mj") == energy);
}

TEST_CASE("a switch is refused for a bad actor, a bad target or a bad value, and ignored out of reach")
{
    World w(simtest::dryRoomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId near = sim_world_add_character(w.ptr, kNearHob);
    const SimObjectId far = sim_world_add_character(w.ptr, kFarAway);
    const SimObjectId hob = idOfProp(w, "hob");
    const SimObjectId pan = idOfProp(w, "pan");

    CHECK(sim_world_input_heater(nullptr, near, hob, 1) == 0);
    CHECK(sim_world_input_heater(w.ptr, SIM_NO_OBJECT, hob, 1) == 0); // no actor
    CHECK(sim_world_input_heater(w.ptr, pan, hob, 1) == 0);           // the actor is not a character
    CHECK(sim_world_input_heater(w.ptr, near, pan, 1) == 0);          // the target is not a hob
    CHECK(sim_world_input_heater(w.ptr, near, 9999, 1) == 0);         // the target does not exist
    CHECK(sim_world_input_heater(w.ptr, near, hob, 2) == 0);          // not 0 or 1
    CHECK(sim_world_input_heater(w.ptr, near, hob, -1) == 0);
    sim_world_step(w.ptr);
    CHECK(sim_world_heater_state(w.ptr, hob) == 0);

    REQUIRE(sim_world_input_heater(w.ptr, far, hob, 1) == 1);
    sim_world_step(w.ptr);
    CHECK(sim_world_heater_state(w.ptr, hob) == 0); // queued, but too far to reach

    REQUIRE(sim_world_input_heater(w.ptr, near, hob, 1) == 1);
    sim_world_step(w.ptr);
    CHECK(sim_world_heater_state(w.ptr, hob) == 1);
}

TEST_CASE("the pan levels off at the hob's limit because its air loss is far below the hob's power")
{
    World w(simtest::dryRoomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kNearHob);
    REQUIRE(sim_world_input_heater(w.ptr, cook, idOfProp(w, "hob"), 1) == 1);
    // The aluminium hands the air 10 W/(m2 K) over 0.092 m2, under 1 W per kelvin, so 1500 W
    // would level it near 1600 K above the air. The hob's 250 C limit comes first, in about 220 s.
    steps(w, 60 * 300);
    const double t300 = panC(w);
    steps(w, 60 * 100);
    const double t400 = panC(w);
    CHECK(t400 <= 250.0);
    CHECK(t400 > 249.0);
    CHECK(t400 - t300 < 0.5);
}

TEST_CASE("the switch is part of the state: clones agree and a different switch differs")
{
    World a(simtest::dryRoomDesc());
    REQUIRE(a.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(a.ptr, kNearHob);
    const SimObjectId hob = idOfProp(a, "hob");
    steps(a, 5);
    const uint64_t before = sim_world_state_hash(a.ptr);
    REQUIRE(sim_world_input_heater(a.ptr, cook, hob, 1) == 1);
    sim_world_step(a.ptr);
    SimWorld* copy = sim_world_clone(a.ptr);
    REQUIRE(copy != nullptr);
    CHECK(sim_world_heater_state(copy, hob) == 1);
    for (int i = 0; i < 30; ++i)
    {
        sim_world_step(a.ptr);
        sim_world_step(copy);
    }
    CHECK(sim_world_state_hash(a.ptr) == sim_world_state_hash(copy));
    CHECK(sim_world_state_hash(a.ptr) != before);
    sim_world_destroy(copy);
}
