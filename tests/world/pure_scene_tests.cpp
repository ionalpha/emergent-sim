// A scene made only of content files: a prop with a `light` aspect and a stove with a switch. Nothing
// here names that scene in C++ beyond its id; the same calls would run any other scene.
// The loader's refusals for the `heater` and `light` blocks are tested with a file that is valid
// except for the one value under test.

#include "sim/characters.h"
#include "sim/heater.h"
#include "sim/scene.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <string>

using simtest::Bundle;
using simtest::World;

namespace
{
Bundle pureContent()
{
    Bundle b = simtest::readDirectory(SIM_CONTENT_DIR);
    Bundle extra = simtest::readDirectory(SIM_TEST_CONTENT_DIR);
    for (size_t i = 0; i < extra.texts.size(); ++i)
        b.add(extra.kinds[i], extra.texts[i]);
    return b;
}

SimObjectId idOfProp(const World& w, const char* prop)
{
    const int32_t n = sim_world_object_count(w.ptr);
    for (int32_t i = 0; i < n; ++i)
    {
        const char* p = sim_world_object_prop(w.ptr, i);
        SimObjectInfo info{};
        if (p && std::string(p) == prop && sim_world_object_info(w.ptr, i, &info))
            return info.id;
    }
    return SIM_NO_OBJECT;
}

void steps(World& w, int n)
{
    for (int i = 0; i < n; ++i)
        sim_world_step(w.ptr);
}

const float kNearStove[3] = {1.0f, 0.05f, 1.2f};

// A scene with one box prop whose json is `prop`, loaded alone from small fixtures.
const char* const kMaterial = R"({
  "id": "m",
  "source": "test fixture",
  "licence": "CC0-1.0",
  "physical": { "density": 500.0, "friction": 0.5, "restitution": 0.2 }
})";

const char* const kScene = R"({
  "id": "s",
  "grid": { "cells": [4, 4, 4], "cell_size": 0.5 },
  "heat": { "ambient": 20.0, "conductivity": 1, "divisor": 8 },
  "physics": { "gravity": [0.0, -9.81, 0.0], "foreign_material": "m" },
  "shell": { "material": "m", "thickness": 0.1, "convex_radius": 0.01 },
  "place": [{ "prop": "box", "at": [1.0, 1.0, 1.0] }]
})";

// `extra` is one more aspect block, written as `"name": { ... }`; it goes beside `body`.
std::string propWith(const std::string& extra, bool isStatic = true)
{
    return std::string(R"({"id": "box", "material": "m", "aspects": { "body": { "static": )") +
           (isStatic ? "true" : "false") +
           R"(, "continuous": false, "collision": [{ "box": { "half": [0.1, 0.1, 0.1] } }], "convex_radius": 0.01 })" +
           (extra.empty() ? "" : ", " + extra) + "} }";
}

Bundle fixture(const std::string& prop, const std::string& scene = kScene)
{
    Bundle b;
    b.add(SIM_CONTENT_MATERIAL, kMaterial);
    b.add(SIM_CONTENT_PROP, prop);
    b.add(SIM_CONTENT_SCENE, scene);
    return b;
}

std::string loadError(const Bundle& b)
{
    simtest::Scene s(b, "s");
    return s.ptr ? "" : s.error;
}

void refused(const std::string& extra, const std::string& mentions, bool isStatic = true)
{
    const std::string error = loadError(fixture(propWith(extra, isStatic)));
    INFO("block: ", extra, " error was: ", error);
    CHECK(!error.empty());
    CHECK(error.find(mentions) != std::string::npos);
}

uint64_t hashOf(const Bundle& b)
{
    simtest::Scene s(b, "s");
    REQUIRE_MESSAGE(s.ptr != nullptr, s.error);
    const SimWorldDesc desc = sim_scene_world_desc(s.ptr);
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    return sim_world_state_hash(w.ptr);
}
} // namespace

TEST_CASE("a scene of only new content loads, runs and hashes, and two runs agree")
{
    const Bundle content = pureContent();
    simtest::Scene scene(content, "pure_scene");
    REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
    const SimWorldDesc desc = sim_scene_world_desc(scene.ptr);
    World a(desc);
    World b(desc);
    REQUIRE(a.ptr != nullptr);
    REQUIRE(b.ptr != nullptr);
    CHECK(idOfProp(a, "test_stove") != SIM_NO_OBJECT);
    CHECK(idOfProp(a, "test_lantern") != SIM_NO_OBJECT);
    const uint64_t start = sim_world_state_hash(a.ptr);
    CHECK(start == sim_world_state_hash(b.ptr));
    steps(a, 240);
    steps(b, 240);
    CHECK(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    CHECK(sim_world_state_hash(a.ptr) != start);
}

TEST_CASE("the stove starts off, a character in reach switches it on, and every joule is accounted")
{
    const Bundle content = pureContent();
    simtest::Scene scene(content, "pure_scene");
    REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
    const SimWorldDesc desc = sim_scene_world_desc(scene.ptr);
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kNearStove);
    const SimObjectId stove = idOfProp(w, "test_stove");
    CHECK(sim_world_heater_state(w.ptr, stove) == 0);

    const auto air0 = sim_world_measure(w.ptr, "air_mc");
    steps(w, 60);
    CHECK(sim_world_measure(w.ptr, "source_mj") == 0); // off: nothing went in
    CHECK(sim_world_measure(w.ptr, "air_mc") == air0);

    const auto held = sim_world_measure(w.ptr, "grid_energy_mj") - sim_world_measure(w.ptr, "source_mj");
    REQUIRE(sim_world_input_heater(w.ptr, cook, stove, 1) == 1);
    steps(w, 41); // the switch reaches the air one step after it is applied: 40 heated steps
    CHECK(sim_world_heater_state(w.ptr, stove) == 1);
    // At most 1200 W for 40 steps of 1/60 s (800 J); this stove has a max_c, so it may take less.
    const auto put = sim_world_measure(w.ptr, "source_mj");
    CHECK(put > 0);
    CHECK(put <= 800000);
    CHECK(sim_world_measure(w.ptr, "grid_energy_mj") - put == held);
    CHECK(sim_world_measure(w.ptr, "air_mc") > air0);

    REQUIRE(sim_world_input_heater(w.ptr, cook, stove, 0) == 1);
    steps(w, 2);
    const auto stopped = sim_world_measure(w.ptr, "source_mj");
    steps(w, 60);
    CHECK(sim_world_measure(w.ptr, "source_mj") == stopped);
}

TEST_CASE("a heater's watts are the energy it puts in: power times time, to the millijoule it can hold")
{
    const Bundle b = fixture(propWith(R"("heater": { "power_w": 500.0, "warms": "air", "switch": { "reach_m": 2.0 } })"));
    simtest::Scene scene(b, "s");
    REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
    const SimWorldDesc desc = sim_scene_world_desc(scene.ptr);
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    const float at[3] = {1.0f, 0.05f, 1.5f};
    const SimObjectId cook = sim_world_add_character(w.ptr, at);
    const SimObjectId heater = idOfProp(w, "box");
    const auto held = sim_world_measure(w.ptr, "grid_energy_mj") - sim_world_measure(w.ptr, "source_mj");
    REQUIRE(sim_world_input_heater(w.ptr, cook, heater, 1) == 1);
    steps(w, 61); // 60 heated steps: one second at 500 W is 500 J
    const auto put = sim_world_measure(w.ptr, "source_mj");
    CHECK(put > 500000 * 0.9999);
    CHECK(put < 500000 * 1.0001);
    CHECK(sim_world_measure(w.ptr, "grid_energy_mj") - put == held);
}

TEST_CASE("the stove's max_c holds the source cell: far less goes in than its power would give")
{
    const Bundle content = pureContent();
    simtest::Scene scene(content, "pure_scene");
    REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
    const SimWorldDesc desc = sim_scene_world_desc(scene.ptr);
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kNearStove);
    REQUIRE(sim_world_input_heater(w.ptr, cook, idOfProp(w, "test_stove"), 1) == 1);
    steps(w, 601); // 600 heated steps: 10 s at 1200 W would be 12,000,000 mJ with no limit
    const auto put = sim_world_measure(w.ptr, "source_mj");
    CHECK(put > 0);
    CHECK(put < 6000000); // under half of the unlimited amount (about 3,200,000 mJ measured)
}

TEST_CASE("a light block is for the host: it changes nothing the simulation hashes")
{
    const std::string light = R"("light": { "colour": [1.0, 0.5, 0.25], "energy": 2.0, "range": 6.0 })";
    const std::string other = R"("light": { "colour": [0.1, 0.2, 0.3], "energy": 9.0, "range": 1.0, "offset": [0.0, 1.0, 0.0], "follows_temperature": true })";
    const uint64_t none = hashOf(fixture(propWith("")));
    CHECK(hashOf(fixture(propWith(light))) == none);
    CHECK(hashOf(fixture(propWith(other))) == none);
}

TEST_CASE("a heater block is state: its power and switch change the world hash")
{
    const uint64_t a = hashOf(fixture(propWith(R"("heater": { "power_w": 500.0, "warms": "air" })")));
    const uint64_t b = hashOf(fixture(propWith(R"("heater": { "power_w": 600.0, "warms": "air" })")));
    const uint64_t c = hashOf(fixture(propWith(R"("heater": { "power_w": 500.0, "warms": "air", "switch": { "reach_m": 1.0 } })")));
    CHECK(a != b);
    CHECK(a != c);
}

TEST_CASE("a clone of a world with a switched stove agrees with it as it runs")
{
    const Bundle content = pureContent();
    simtest::Scene scene(content, "pure_scene");
    REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
    const SimWorldDesc desc = sim_scene_world_desc(scene.ptr);
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kNearStove);
    const SimObjectId stove = idOfProp(w, "test_stove");
    steps(w, 10);
    REQUIRE(sim_world_input_heater(w.ptr, cook, stove, 1) == 1);
    steps(w, 5);
    SimWorld* copy = sim_world_clone(w.ptr);
    REQUIRE(copy != nullptr);
    CHECK(sim_world_heater_state(copy, stove) == 1);
    for (int i = 0; i < 60; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy);
    }
    CHECK(sim_world_state_hash(w.ptr) == sim_world_state_hash(copy));
    sim_world_destroy(copy);
}

TEST_CASE("the old heat_source and hob keys are gone")
{
    refused(R"("heat_source": { "degrees_per_step": 0.5 })", "heat_source");
    refused(R"("hob": { "power_w": 1000.0 })", "hob");
}

TEST_CASE("a heater block outside its ranges is refused with the field named")
{
    refused(R"("heater": { "warms": "air" })", "power_w");
    refused(R"("heater": { "power_w": 0.0, "warms": "air" })", "power_w");
    refused(R"("heater": { "power_w": 100001.0, "warms": "air" })", "power_w");
    refused(R"("heater": { "power_w": 100.0, "warms": "water" })", "warms");
    refused(R"("heater": { "power_w": 100.0, "warms": "air", "max_c": 1001.0 })", "max_c");
    refused(R"("heater": { "power_w": 100.0, "warms": "air", "switch": { "reach_m": 0.0 } })", "reach_m");
    refused(R"("heater": { "power_w": 100.0, "warms": "air", "colour": 1 })", "colour");
    refused(R"("heater": { "power_w": 100.0, "warms": "air", "contact_m": 0.02 })", "contact_m");
    refused(R"("heater": { "power_w": 100.0, "warms": "resting" })", "contact_m");
    refused(R"("heater": { "power_w": 100.0, "warms": "air" })", "static", false);
}

TEST_CASE("a heater that adds more than 100 degrees a step to its cell is refused")
{
    // A 0.5 m cell holds 150.75 J per kelvin, so 100 kW is 11 degrees a step and loads.
    CHECK(loadError(fixture(propWith(R"("heater": { "power_w": 100000.0, "warms": "air" })"))).empty());
    // A 1 cm cell holds 1.206 mJ per kelvin: the same 100 kW would be over a million degrees a step.
    const std::string tiny = R"({
      "id": "s", "grid": { "cells": [4, 4, 4], "cell_size": 0.01 },
      "heat": { "ambient": 20.0, "conductivity": 1, "divisor": 8 },
      "physics": { "gravity": [0.0, -9.81, 0.0], "foreign_material": "m" },
      "place": [{ "prop": "box", "at": [0.02, 0.02, 0.02] }] })";
    const std::string error = loadError(fixture(propWith(R"("heater": { "power_w": 100000.0, "warms": "air" })"), tiny));
    CHECK(error.find("degrees per step") != std::string::npos);
}

TEST_CASE("a light block outside its ranges is refused with the field named")
{
    refused(R"("light": { "energy": 1.0, "range": 5.0 })", "colour");
    refused(R"("light": { "colour": [1.0, 1.0, 2.0], "energy": 1.0, "range": 5.0 })", "colour");
    refused(R"("light": { "colour": [1.0, 1.0, 1.0], "energy": 101.0, "range": 5.0 })", "energy");
    refused(R"("light": { "colour": [1.0, 1.0, 1.0], "energy": 1.0, "range": 0.0 })", "range");
    refused(R"("light": { "colour": [1.0, 1.0, 1.0], "energy": 1.0, "range": 5.0, "lumens": 3 })", "lumens");
}
