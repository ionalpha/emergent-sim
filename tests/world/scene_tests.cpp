// The scene loader: content files in, a world out. Every refusal is tested with a file that is
// valid except for the one value under test, so a failure names the check that let it through.

#include "sim/heat.h"
#include "sim/scene.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <string>

using simtest::Bundle;
using simtest::World;

namespace
{
const char* const kMaterial = R"({
  "id": "m",
  "source": "test fixture",
  "licence": "CC0-1.0",
  "physical": { "density": 500.0, "friction": 0.5, "restitution": 0.2 }
})";

const char* const kProp = R"({
  "id": "box",
  "material": "m",
  "aspects": {
    "body": {
      "static": false,
      "continuous": false,
      "collision": [{ "box": { "half": [0.1, 0.1, 0.1] } }],
      "convex_radius": 0.01
    }
  }
})";

const char* const kScene = R"({
  "id": "s",
  "grid": { "cells": [4, 4, 4], "cell_size": 0.5 },
  "heat": { "ambient": 20.0, "conductivity": 1, "divisor": 8 },
  "physics": { "gravity": [0.0, -9.81, 0.0], "foreign_material": "m" },
  "shell": { "material": "m", "thickness": 0.1, "convex_radius": 0.01 },
  "place": [{ "prop": "box", "at": [1.0, 1.0, 1.0] }]
})";

// Replaces the first `from` in `text`; the test fails if `from` is not there, so a typo in a
// test cannot turn a refusal test into one that never refuses.
std::string with(std::string text, const std::string& from, const std::string& to)
{
    const size_t at = text.find(from);
    REQUIRE_MESSAGE(at != std::string::npos, "fixture does not contain: " << from);
    text.replace(at, from.size(), to);
    return text;
}

Bundle fixture(const std::string& material = kMaterial, const std::string& prop = kProp, const std::string& scene = kScene)
{
    Bundle b;
    b.add(SIM_CONTENT_MATERIAL, material);
    b.add(SIM_CONTENT_PROP, prop);
    b.add(SIM_CONTENT_SCENE, scene);
    return b;
}

// Loads `s` from the bundle; returns the error text, empty on success.
std::string loadError(const Bundle& b)
{
    simtest::Scene s(b, "s");
    if (s.ptr)
        return "";
    REQUIRE(!s.error.empty());
    return s.error;
}

// Expects a refusal whose message names `mentions`.
void refused(const Bundle& b, const std::string& mentions)
{
    const std::string error = loadError(b);
    INFO("error was: ", error);
    CHECK(!error.empty());
    CHECK(error.find(mentions) != std::string::npos);
}

uint64_t worldHash(const Bundle& b)
{
    simtest::Scene s(b, "s");
    REQUIRE_MESSAGE(s.ptr != nullptr, s.error);
    const SimWorldDesc desc = sim_scene_world_desc(s.ptr);
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    return sim_world_state_hash(w.ptr);
}
} // namespace

TEST_CASE("the radiator's watts give the heat the old degrees-per-step source gave, bit for bit")
{
    // The radiator used to add 0.5 C to its cell each step. It now says 565.3125 W, which is exactly
    // 0.5 C per step in a 0.25 m cell of air (18843.75 mJ per K), so the grid sees the same amount.
    // The room's state hash moved when the heater block replaced the old fields, because the hash
    // covers the props' own layout; the heat did not. 2032926720 is the heat total after 600 steps
    // measured on the build before the change.
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    CHECK(sim_world_heat_params(w.ptr).source_amount == SIM_FIXED_ONE / 2);
    for (int i = 0; i < 600; ++i)
        sim_world_step(w.ptr);
    CHECK(sim_world_heat_total(w.ptr) == 2032926720);
}

TEST_CASE("a prop and a material written as data become an object in the world")
{
    Bundle b = fixture();
    simtest::Scene s(b, "s");
    REQUIRE_MESSAGE(s.ptr != nullptr, s.error);
    CHECK(sim_scene_object_count(s.ptr) == 7); // six shell boxes and the placed prop
    const SimWorldDesc desc = sim_scene_world_desc(s.ptr);
    CHECK(desc.cells_x == 4);
    CHECK(desc.cell_size == doctest::Approx(0.5f));
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_object_count(w.ptr) == 7);
    CHECK(std::string(sim_world_object_prop(w.ptr, 0)).empty());
    CHECK(std::string(sim_world_object_prop(w.ptr, 6)) == "box");
    float pos[3] = {};
    float rot[4] = {};
    REQUIRE(sim_world_object_pose(w.ptr, 6, pos, rot) == 1);
    CHECK(pos[0] == doctest::Approx(1.0f));
    CHECK(pos[1] == doctest::Approx(1.0f));
    CHECK(pos[2] == doctest::Approx(1.0f));
}

TEST_CASE("the scene can be freed as soon as the world exists")
{
    Bundle b = fixture();
    SimWorld* world = nullptr;
    {
        simtest::Scene s(b, "s");
        REQUIRE(s.ptr != nullptr);
        const SimWorldDesc desc = sim_scene_world_desc(s.ptr);
        world = sim_world_create(&desc);
    }
    REQUIRE(world != nullptr);
    CHECK(std::string(sim_world_object_prop(world, 6)) == "box");
    sim_world_step(world);
    sim_world_destroy(world);
}

TEST_CASE("the shipped room has the objects, poses and heat source the old hard-coded room had")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    CHECK(desc.cells_x == 16);
    CHECK(desc.cells_y == 10);
    CHECK(desc.cells_z == 12);
    CHECK(desc.cell_size == 0.25f);
    CHECK(desc.conductivity == 1);
    CHECK(desc.divisor == 8);
    CHECK(desc.gravity[1] == doctest::Approx(-9.81f));

    const SimHeatParams heat = sim_world_heat_params(w.ptr);
    CHECK(heat.source_index == 3 + 1 * 16 + 0 * 16 * 10); // the cell holding the radiator's centre
    CHECK(heat.source_amount == SIM_FIXED_ONE / 2);

    // Shell 6, placements 19, lamp chain 4, blind 15, cord links 16 and plug.
    REQUIRE(sim_world_object_count(w.ptr) == 61);
    CHECK(std::string(sim_world_object_prop(w.ptr, 22)) == "wall_socket");
    CHECK(std::string(sim_world_object_prop(w.ptr, 23)) == "aquarium");
    CHECK(std::string(sim_world_object_prop(w.ptr, 24)) == "aquarium_cabinet");
    SimObjectInfo tank{}, cabinet{};
    float tankAt[3]{}, cabinetAt[3]{}, rotation[4]{};
    REQUIRE(sim_world_object_info(w.ptr, 23, &tank));
    REQUIRE(sim_world_object_info(w.ptr, 24, &cabinet));
    REQUIRE(sim_world_object_pose(w.ptr, 23, tankAt, rotation));
    REQUIRE(sim_world_object_pose(w.ptr, 24, cabinetAt, rotation));
    CHECK(cabinet.is_static == 1);
    CHECK(cabinetAt[1] == doctest::Approx(cabinet.extents[1]));
    CHECK(tankAt[1] - tank.extents[1] == doctest::Approx(cabinetAt[1] + cabinet.extents[1]));
    for (int axis : {0, 2})
        CHECK(std::abs(tankAt[axis] - cabinetAt[axis]) + tank.extents[axis] <= cabinet.extents[axis]);
    CHECK(cabinetAt[2] + cabinet.extents[2] < 0.6f);
    CHECK(tankAt[2] + 0.158f > cabinetAt[2] + cabinet.extents[2]);
    struct Expect
    {
        const char* prop;
        int32_t isStatic;
        float at[3];
    };
    const Expect expected[] = {
        {"radiator", 1, {0.875f, 0.375f, 0.125f}},
        {"towel", 0, {1.0f, 1.4f, 0.6f}},
        {"photograph", 0, {2.6f, 1.2f, 0.8f}},
        {"crate", 0, {1.6f, 0.4f, 1.4f}},
        {"crate", 0, {1.95f, 0.7f, 1.6f}},
        {"crate", 0, {2.3f, 1.0f, 1.4f}},
        {"crate", 0, {1.6f, 1.3f, 1.6f}},
        {"crate", 0, {1.95f, 1.6f, 1.4f}},
        {"crate", 0, {2.3f, 1.9f, 1.6f}},
    };
    for (int i = 0; i < 9; ++i)
    {
        const int32_t index = 6 + i; // the six shell boxes come first
        INFO("object ", index);
        SimObjectInfo info{};
        REQUIRE(sim_world_object_info(w.ptr, index, &info) == 1);
        CHECK(info.kind == SIM_OBJECT_PROP);
        CHECK(info.is_static == expected[i].isStatic);
        CHECK(std::string(sim_world_object_prop(w.ptr, index)) == expected[i].prop);
        float pos[3] = {};
        float rot[4] = {};
        REQUIRE(sim_world_object_pose(w.ptr, index, pos, rot) == 1);
        for (int a = 0; a < 3; ++a)
            CHECK(pos[a] == doctest::Approx(expected[i].at[a]));
    }

    SimObjectInfo radiator{};
    sim_world_object_info(w.ptr, 6, &radiator);
    CHECK(radiator.extents[0] == doctest::Approx(0.4f));
    CHECK(radiator.extents[1] == doctest::Approx(0.3f));
    CHECK(radiator.extents[2] == doctest::Approx(0.05f));

    // The second crate is turned 0.4 rad about y: quaternion (0, sin 0.2, 0, cos 0.2).
    float pos[3] = {};
    float rot[4] = {};
    REQUIRE(sim_world_object_pose(w.ptr, 10, pos, rot) == 1);
    CHECK(rot[0] == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(rot[1] == doctest::Approx(std::sin(0.2f)).epsilon(1e-5));
    CHECK(rot[2] == doctest::Approx(0.0f).epsilon(1e-5));
    CHECK(rot[3] == doctest::Approx(std::cos(0.2f)).epsilon(1e-5));
}

TEST_CASE("the same content gives the same world hash, and extra files that are not placed change nothing")
{
    Bundle a = fixture();
    Bundle b = fixture();
    CHECK(worldHash(a) == worldHash(b));

    Bundle extra = fixture();
    extra.add(SIM_CONTENT_MATERIAL, with(kMaterial, "\"id\": \"m\"", "\"id\": \"unused\""));
    CHECK(worldHash(extra) == worldHash(a));
}

TEST_CASE("data that can change the simulation changes the world hash, so peers with different data are told apart")
{
    const uint64_t base = worldHash(fixture());
    const struct
    {
        const char* what;
        std::string material;
        std::string prop;
        std::string scene;
    } variants[] = {
        {"friction", with(kMaterial, "\"friction\": 0.5", "\"friction\": 0.6"), kProp, kScene},
        {"restitution", with(kMaterial, "\"restitution\": 0.2", "\"restitution\": 0.3"), kProp, kScene},
        {"density", with(kMaterial, "\"density\": 500.0", "\"density\": 600.0"), kProp, kScene},
        {"measured conductivity", with(kMaterial, "\"restitution\": 0.2", "\"restitution\": 0.2, \"conductivity\": 0.8"),
         kProp, kScene},
        {"water capacity", with(kMaterial, "\"restitution\": 0.2",
                                "\"restitution\": 0.2, \"water\": { \"capacity\": 0.1, \"release_rate\": 0.5 }"),
         kProp, kScene},
        {"collision size", kMaterial, with(kProp, "[0.1, 0.1, 0.1]", "[0.1, 0.1, 0.12]"), kScene},
        {"continuous", kMaterial, with(kProp, "\"continuous\": false", "\"continuous\": true"), kScene},
        {"gravity", kMaterial, kProp, with(kScene, "-9.81", "-9.80")},
        {"cell size", kMaterial, kProp, with(kScene, "\"cell_size\": 0.5", "\"cell_size\": 0.4")},
        {"ambient", kMaterial, kProp, with(kScene, "\"ambient\": 20.0", "\"ambient\": 21.0")},
        {"heat divisor", kMaterial, kProp, with(kScene, "\"divisor\": 8", "\"divisor\": 9")},
        {"placement", kMaterial, kProp, with(kScene, "[1.0, 1.0, 1.0]", "[1.0, 1.0, 1.1]")},
        {"shell thickness", kMaterial, kProp, with(kScene, "\"thickness\": 0.1", "\"thickness\": 0.2")},
    };
    for (const auto& v : variants)
    {
        INFO("changing ", v.what);
        CHECK(worldHash(fixture(v.material, v.prop, v.scene)) != base);
    }
}

TEST_CASE("a numeric field of the world description changes the hash and bad ones are refused")
{
    Bundle b = fixture();
    simtest::Scene s(b, "s");
    REQUIRE(s.ptr != nullptr);
    const SimWorldDesc base = sim_scene_world_desc(s.ptr);
    World ref(base);
    REQUIRE(ref.ptr != nullptr);

    SimWorldDesc d = base;
    d.gravity[1] = -1.62f;
    World moon(d);
    REQUIRE(moon.ptr != nullptr);
    CHECK(sim_world_state_hash(moon.ptr) != sim_world_state_hash(ref.ptr));

    d = base;
    d.gravity[0] = std::numeric_limits<float>::quiet_NaN();
    CHECK(World(d).ptr == nullptr);
    d = base;
    d.gravity[2] = std::numeric_limits<float>::infinity();
    CHECK(World(d).ptr == nullptr);
    d = base;
    d.gravity[1] = -SIM_MAX_GRAVITY * 2.0f;
    CHECK(World(d).ptr == nullptr);
}

TEST_CASE("a container is data: capacity, contents and an opening in the prop's frame")
{
    const std::string jug = with(kProp, R"("convex_radius": 0.01
    })",
                                 R"("convex_radius": 0.01
    },
    "container": {
      "capacity_g": 1500.0,
      "contents_g": 1000.0,
      "opening": { "at": [0.0, 0.1, 0.0], "direction": [0.0, 2.0, 0.0] }
    })");
    const uint64_t full = worldHash(fixture(kMaterial, jug));
    const auto area = with(jug, "\"opening\"", "\"exposed_area_cm2\": 920, \"opening\"");
    REQUIRE(loadError(fixture(kMaterial, area)).empty());
    CHECK(worldHash(fixture(kMaterial, area)) != full);
    refused(fixture(kMaterial, with(area, "920,", "0,")), "exposed_area_cm2");
    refused(fixture(kMaterial, with(area, "920,", "1000001,")), "exposed_area_cm2");
    CHECK(full != worldHash(fixture()));
    CHECK(worldHash(fixture(kMaterial, with(jug, "1000.0", "900.0"))) != full);
    CHECK(worldHash(fixture(kMaterial, with(jug, "1500.0", "1600.0"))) != full);
    CHECK(worldHash(fixture(kMaterial, with(jug, "[0.0, 2.0, 0.0]", "[1.0, 0.0, 0.0]"))) != full);
    CHECK(worldHash(fixture(kMaterial, with(jug, "contents_g\": 1000.0", "contents_g\": 0.0"))) != full); // empty is a legal start
    CHECK(worldHash(fixture(kMaterial, with(jug, "contents_g\": 1000.0", "contents_g\": 1500.0"))) != full); // so is full
}

TEST_CASE("a container is refused when its numbers cannot be true")
{
    const std::string jug = with(kProp, R"("convex_radius": 0.01
    })",
                                 R"("convex_radius": 0.01
    },
    "container": {
      "capacity_g": 1500.0,
      "contents_g": 1000.0,
      "opening": { "at": [0.0, 0.1, 0.0], "direction": [0.0, 1.0, 0.0] }
    })");
    REQUIRE(loadError(fixture(kMaterial, jug)).empty());
    refused(fixture(kMaterial, with(jug, "\"contents_g\": 1000.0", "\"contents_g\": 1500.5")), "contents_g");
    refused(fixture(kMaterial, with(jug, "\"contents_g\": 1000.0", "\"contents_g\": -1.0")), "contents_g");
    refused(fixture(kMaterial, with(jug, "\"capacity_g\": 1500.0", "\"capacity_g\": 0.0")), "capacity_g");
    refused(fixture(kMaterial, with(jug, "\"capacity_g\": 1500.0", "\"capacity_g\": 2000000.0")), "capacity_g");
    refused(fixture(kMaterial, with(jug, "[0.0, 0.1, 0.0], \"direction\"", "[0.0, 0.5, 0.0], \"direction\"")),
            "container.opening.at");
    refused(fixture(kMaterial, with(jug, "\"direction\": [0.0, 1.0, 0.0]", "\"direction\": [0.0, 0.0, 0.0]")), "direction");
    refused(fixture(kMaterial, with(jug, "\"opening\"", "\"mouth\"")), "container");
    refused(fixture(kMaterial, with(jug, "\"capacity_g\": 1500.0,", "\"capacity_g\": 1500.0, \"temperature\": 20.0,")),
            "temperature");
    refused(fixture(kMaterial, with(jug, "\"capacity_g\": 1500.0,", "")), "capacity_g");
}

TEST_CASE("a placement may start a container with its own water")
{
    const std::string jug = with(kProp, R"("convex_radius": 0.01
    })",
                                 R"("convex_radius": 0.01
    },
    "container": {
      "capacity_g": 1500.0,
      "contents_g": 0.0,
      "opening": { "at": [0.0, 0.1, 0.0], "direction": [0.0, 1.0, 0.0] }
    })");
    const std::string at = "\"at\": [1.0, 1.0, 1.0]";
    const std::string filled = with(kScene, at, at + ", \"contents_g\": 250.0");
    REQUIRE(loadError(fixture(kMaterial, jug, filled)).empty());
    const uint64_t dry = worldHash(fixture(kMaterial, jug));
    const uint64_t wet = worldHash(fixture(kMaterial, jug, filled));
    CHECK(wet != dry);
    CHECK(worldHash(fixture(kMaterial, jug, with(filled, "250.0", "300.0"))) != wet);
    refused(fixture(kMaterial, jug, with(filled, "250.0", "1500.5")), "contents_g");
    refused(fixture(kMaterial, jug, with(filled, "250.0", "-1.0")), "contents_g");
    refused(fixture(kMaterial, jug, with(filled, "250.0", "\"lots\"")), "contents_g");
    refused(fixture(kMaterial, kProp, filled), "contents_g"); // a box holds no liquid
}

TEST_CASE("values outside their range are refused with the field named")
{
    refused(fixture(with(kMaterial, "\"density\": 500.0", "\"density\": 0.0")), "density");
    refused(fixture(with(kMaterial, "\"friction\": 0.5", "\"friction\": -0.1")), "friction");
    refused(fixture(with(kMaterial, "\"restitution\": 0.2", "\"restitution\": 1.5")), "restitution");
    refused(fixture(with(kMaterial, "\"restitution\": 0.2", "\"restitution\": 0.2, \"conductivity\": 0.0")), "conductivity");
    refused(fixture(with(kMaterial, "\"restitution\": 0.2",
                         "\"restitution\": 0.2, \"water\": { \"capacity\": -1.0, \"release_rate\": 0.5 }")),
            "capacity");
    refused(fixture(kMaterial, with(kProp, "[0.1, 0.1, 0.1]", "[0.1, 0.0, 0.1]")), "half");
    const char* box = R"("box": { "half": [0.1, 0.1, 0.1] })";
    refused(fixture(kMaterial, with(kProp, box, R"("cylinder": {"radius": 0, "half_height": 0.1})")), "radius");
    refused(fixture(kMaterial, with(kProp, box, R"("cylinder": {"radius": 0.1})")), "half_height");
    refused(fixture(kMaterial, with(kProp, "\"convex_radius\": 0.01", "\"convex_radius\": 0.5")), "convex_radius");
    refused(fixture(kMaterial, with(with(kProp, "\"static\": false", "\"static\": true"), "\"continuous\": false",
                                    "\"continuous\": true")),
            "dynamic");
    refused(fixture(kMaterial, kProp, with(kScene, "[4, 4, 4]", "[0, 4, 4]")), "cells");
    refused(fixture(kMaterial, kProp, with(kScene, "[4, 4, 4]", "[4, 4, 513]")), "cells");
    refused(fixture(kMaterial, kProp, with(kScene, "\"cell_size\": 0.5", "\"cell_size\": 0.0")), "cell_size");
    refused(fixture(kMaterial, kProp, with(kScene, "\"conductivity\": 1", "\"conductivity\": 17")), "conductivity");
    refused(fixture(kMaterial, kProp, with(kScene, "\"divisor\": 8", "\"divisor\": 6")), "divisor");
    refused(fixture(kMaterial, kProp, with(kScene, "\"conductivity\": 1", "\"conductivity\": 1.5")), "conductivity");
    refused(fixture(kMaterial, kProp, with(kScene, "-9.81", "-5000.0")), "gravity");
    refused(fixture(kMaterial, kProp, with(kScene, "\"thickness\": 0.1", "\"thickness\": 0.0")), "thickness");
    refused(fixture(kMaterial, kProp, with(kScene, "[1.0, 1.0, 1.0]", "[1.0, 1.0, 5000.0]")), "at");
    refused(fixture(kMaterial, kProp,
                    with(kScene, "\"at\": [1.0, 1.0, 1.0]",
                         "\"at\": [1.0, 1.0, 1.0], \"rotation\": { \"axis\": [0, 0, 0], \"radians\": 1.0 }")),
            "axis");
}

TEST_CASE("keys the format does not have are refused, never ignored")
{
    refused(fixture(with(kMaterial, "\"id\": \"m\",", "\"id\": \"m\", \"hardness\": 3,")), "hardness");
    refused(fixture(kMaterial, with(kProp, "\"id\": \"box\",", "\"id\": \"box\", \"mass\": 3,")), "mass");
    refused(fixture(kMaterial, kProp, with(kScene, "\"id\": \"s\",", "\"id\": \"s\", \"gravity\": 3,")), "gravity");
    refused(fixture(kMaterial, kProp, with(kScene, "\"cell_size\": 0.5", "\"cell_size\": 0.5, \"cells_x\": 3")), "cells_x");
    refused(fixture(with(kMaterial, "\"density\": 500.0", "\"density\": 500.0, \"stickiness\": 1.0")), "stickiness");
}

TEST_CASE("references that do not resolve and ids that clash are refused")
{
    refused(fixture(kMaterial, with(kProp, "\"material\": \"m\"", "\"material\": \"nothing\"")), "nothing");
    refused(fixture(kMaterial, kProp, with(kScene, "\"prop\": \"box\"", "\"prop\": \"nothing\"")), "nothing");
    refused(fixture(kMaterial, kProp, with(kScene, "\"foreign_material\": \"m\"", "\"foreign_material\": \"nothing\"")),
            "nothing");

    Bundle twice = fixture();
    twice.add(SIM_CONTENT_MATERIAL, kMaterial);
    refused(twice, "used twice");

    refused(fixture(kMaterial, with(kProp, "\"id\": \"box\"", "\"id\": \"Bad Id\"")), "id");

    Bundle b = fixture();
    simtest::Scene missing(b, "no_such_scene");
    CHECK(missing.ptr == nullptr);
    CHECK(!missing.error.empty());
}

TEST_CASE("malformed JSON is refused with a line and column")
{
    refused(fixture(kMaterial, kProp, with(kScene, "[4, 4, 4]", "[4, 4, 4,]")), "line");
    refused(fixture(kMaterial, kProp, kScene + std::string(" garbage")), "after the value");
    refused(fixture(with(kMaterial, "\"id\": \"m\",", "\"id\": \"m\", \"id\": \"n\",")), "twice");
    refused(fixture(with(kMaterial, "500.0", "01")), "line");
    refused(fixture(with(kMaterial, "500.0", "1e999")), "out of range");
    refused(fixture(with(kMaterial, "500.0", "+5")), "line");
    refused(fixture(kMaterial, kProp, with(kScene, "\"s\"", "\"s\\q\"")), "escape");
    std::string deep(200, '[');
    refused(fixture(kMaterial, deep + std::string(200, ']'), kScene), "deeply");
}

TEST_CASE("the C API refuses bad arguments")
{
    char error[64] = "unchanged";
    CHECK(sim_scene_load(nullptr, 1, "s", error, sizeof error) == nullptr);
    CHECK(std::string(error) != "unchanged");
    CHECK(sim_scene_load(nullptr, 0, nullptr, error, sizeof error) == nullptr);
    CHECK(sim_scene_load(nullptr, 0, "s", nullptr, 0) == nullptr); // no buffer is fine
    const SimContentFile bad{99, "{}", 2};
    CHECK(sim_scene_load(&bad, 1, "s", error, sizeof error) == nullptr);
    const SimContentFile noData{SIM_CONTENT_SCENE, nullptr, 5};
    CHECK(sim_scene_load(&noData, 1, "s", error, sizeof error) == nullptr);

    sim_scene_destroy(nullptr);
    CHECK(sim_scene_hash(nullptr) == 0);
    CHECK(sim_scene_object_count(nullptr) == 0);
    CHECK(sim_scene_world_desc(nullptr).cells_x == 0);
    CHECK(sim_world_object_prop(nullptr, 0) == nullptr);

    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    CHECK(sim_world_object_prop(w.ptr, -1) == nullptr);
    CHECK(sim_world_object_prop(w.ptr, sim_world_object_count(w.ptr)) == nullptr);

    // A zeroed description is refused: a grid of no cells is not a room.
    SimWorldDesc none{};
    CHECK(World(none).ptr == nullptr);
}

namespace
{
const char* const kChain = R"("chains": [{
    "anchor": [1.0, 1.9, 1.0], "links": 3, "link_length": 0.1, "link_half_width": 0.01,
    "link_mass": 0.1, "link_material": "m", "lamp": "box", "joint": "point", "damping": 0.1
  }])";

std::string sceneWithChain(const std::string& chain = kChain)
{
    return with(kScene, "\"place\"", chain + ", \"place\"");
}
} // namespace

TEST_CASE("a chain is data: its links and lamp become objects and change the world hash")
{
    Bundle b = fixture(kMaterial, kProp, sceneWithChain());
    simtest::Scene s(b, "s");
    REQUIRE_MESSAGE(s.ptr != nullptr, s.error);
    CHECK(sim_scene_object_count(s.ptr) == 7 + 3 + 1);
    World w(sim_scene_world_desc(s.ptr));
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_object_count(w.ptr) == 11);
    SimObjectInfo link{}, lamp{};
    REQUIRE(sim_world_object_info(w.ptr, 7, &link) == 1);
    REQUIRE(sim_world_object_info(w.ptr, 10, &lamp) == 1);
    CHECK(link.kind == SIM_OBJECT_CHAIN_LINK);
    CHECK(lamp.kind == SIM_OBJECT_PROP); // a lamp is a prop; the chain it hangs on is what makes it one
    CHECK(std::string(sim_world_object_prop(w.ptr, 10)) == "box");
    CHECK(worldHash(b) != worldHash(fixture()));
    const struct
    {
        const char* what;
        std::string from, to;
    } variants[] = {
        {"links", "\"links\": 3", "\"links\": 4"},
        {"link length", "\"link_length\": 0.1", "\"link_length\": 0.11"},
        {"link mass", "\"link_mass\": 0.1", "\"link_mass\": 0.2"},
        {"damping", "\"damping\": 0.1", "\"damping\": 0.2"},
        {"anchor", "[1.0, 1.9, 1.0]", "[1.1, 1.9, 1.0]"},
        {"joint", "\"joint\": \"point\", \"damping\": 0.1", "\"joint\": \"swing_twist\", \"swing_limit\": 0.5, \"damping\": 0.1"},
    };
    for (const auto& v : variants)
    {
        INFO("changing ", v.what);
        CHECK(worldHash(fixture(kMaterial, kProp, sceneWithChain(with(kChain, v.from, v.to)))) != worldHash(b));
    }
}

TEST_CASE("a chain with bad numbers is refused with the field named")
{
    const struct
    {
        const char* field;
        std::string from, to;
    } bad[] = {
        {"links", "\"links\": 3", "\"links\": 0"},
        {"links", "\"links\": 3", "\"links\": 65"},
        {"link_length", "\"link_length\": 0.1", "\"link_length\": 0"},
        {"link_length", "\"link_length\": 0.1", "\"link_length\": 11"},
        {"link_half_width", "\"link_half_width\": 0.01", "\"link_half_width\": 0.06"},
        {"link_mass", "\"link_mass\": 0.1", "\"link_mass\": -1"},
        {"link_mass", "\"link_mass\": 0.1", "\"link_mass\": 101"},
        {"damping", "\"damping\": 0.1", "\"damping\": 11"},
        {"joint", "\"point\"", "\"hinge\""},
        {"swing_limit", "\"joint\": \"point\"", "\"joint\": \"swing_twist\""},
        {"swing_limit", "\"damping\": 0.1", "\"damping\": 0.1, \"swing_limit\": 0.5"},
        {"lamp", "\"lamp\": \"box\"", "\"lamp\": \"nothing\""},
        {"anchor", "[1.0, 1.9, 1.0]", "[1.0, 2.5, 1.0]"},
        {"below the floor", "[1.0, 1.9, 1.0]", "[1.0, 0.4, 1.0]"},
    };
    for (const auto& v : bad)
    {
        INFO("changing ", v.field, " from ", v.from, " to ", v.to);
        refused(fixture(kMaterial, kProp, sceneWithChain(with(kChain, v.from, v.to))), v.field);
    }
    refused(fixture(kMaterial, kProp, sceneWithChain(with(kChain, "\"damping\": 0.1", "\"damping\": 0.1, \"colour\": 1"))),
            "colour");
}

namespace
{
const char* const kBlind = R"("blinds": [{
    "top": [1.0, 1.9, 1.0], "along": "z", "slat": "box", "slats": 2, "pitch": 0.45, "tilt": 0.3,
    "cord_inset": 0.05, "link_half_width": 0.005, "link_mass": 0.02, "link_material": "m",
    "joint": "swing_twist", "swing_limit": 0.3, "damping": 0.4
  }])";

std::string sceneWithBlind(const std::string& blind = kBlind)
{
    return with(kScene, "\"place\"", blind + ", \"place\"");
}
} // namespace

TEST_CASE("a blind is data: its cord links and slats become objects and change the world hash")
{
    Bundle b = fixture(kMaterial, kProp, sceneWithBlind());
    simtest::Scene s(b, "s");
    REQUIRE_MESSAGE(s.ptr != nullptr, s.error);
    CHECK(sim_scene_object_count(s.ptr) == 7 + 2 * 3);
    World w(sim_scene_world_desc(s.ptr));
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_object_count(w.ptr) == 13);
    // Per slat, top to bottom: its two cord links, then the slat.
    const SimObjectKind expected[] = {SIM_OBJECT_CHAIN_LINK, SIM_OBJECT_CHAIN_LINK, SIM_OBJECT_PROP,
                                      SIM_OBJECT_CHAIN_LINK, SIM_OBJECT_CHAIN_LINK, SIM_OBJECT_PROP};
    for (int32_t i = 0; i < 6; ++i)
    {
        SimObjectInfo info{};
        REQUIRE(sim_world_object_info(w.ptr, 7 + i, &info) == 1);
        CHECK(info.kind == expected[i]);
    }
    CHECK(std::string(sim_world_object_prop(w.ptr, 9)) == "box");
    CHECK(worldHash(b) != worldHash(fixture()));
    const struct
    {
        const char* what;
        std::string from, to;
    } variants[] = {
        {"slats", "\"slats\": 2", "\"slats\": 1"},
        {"pitch", "\"pitch\": 0.45", "\"pitch\": 0.46"},
        {"tilt", "\"tilt\": 0.3", "\"tilt\": 0.2"},
        {"cord inset", "\"cord_inset\": 0.05", "\"cord_inset\": 0.06"},
        {"along", "\"along\": \"z\"", "\"along\": \"x\""},
        {"link mass", "\"link_mass\": 0.02", "\"link_mass\": 0.03"},
        {"damping", "\"damping\": 0.4", "\"damping\": 0.5"},
        {"top", "[1.0, 1.9, 1.0]", "[1.1, 1.9, 1.0]"},
        {"joint", "\"joint\": \"swing_twist\", \"swing_limit\": 0.3", "\"joint\": \"point\""},
    };
    for (const auto& v : variants)
    {
        INFO("changing ", v.what);
        CHECK(worldHash(fixture(kMaterial, kProp, sceneWithBlind(with(kBlind, v.from, v.to)))) != worldHash(b));
    }
}

TEST_CASE("a blind with bad numbers is refused with the field named")
{
    const struct
    {
        const char* field;
        std::string from, to;
    } bad[] = {
        {"slats", "\"slats\": 2", "\"slats\": 0"},
        {"slats", "\"slats\": 2", "\"slats\": 65"},
        {"below the floor", "\"slats\": 2", "\"slats\": 4"},
        {"pitch", "\"pitch\": 0.45", "\"pitch\": 0"},
        {"pitch", "\"pitch\": 0.45", "\"pitch\": 0.3"},
        {"tilt", "\"tilt\": 0.3", "\"tilt\": 2"},
        {"cord_inset", "\"cord_inset\": 0.05", "\"cord_inset\": 0.1"},
        {"along", "\"along\": \"z\"", "\"along\": \"y\""},
        {"link_half_width", "\"link_half_width\": 0.005", "\"link_half_width\": 0.3"},
        {"link_mass", "\"link_mass\": 0.02", "\"link_mass\": 0"},
        {"link_material", "\"link_material\": \"m\"", "\"link_material\": \"nothing\""},
        {"slat", "\"slat\": \"box\"", "\"slat\": \"nothing\""},
        {"swing_limit", "\"swing_limit\": 0.3", "\"swing_limit\": 0"},
        {"joint", "\"swing_twist\"", "\"hinge\""},
        {"top", "[1.0, 1.9, 1.0]", "[1.0, 2.5, 1.0]"},
    };
    for (const auto& v : bad)
    {
        INFO("changing ", v.field, " from ", v.from, " to ", v.to);
        refused(fixture(kMaterial, kProp, sceneWithBlind(with(kBlind, v.from, v.to))), v.field);
    }
    refused(fixture(kMaterial, kProp, sceneWithBlind(with(kBlind, "\"damping\": 0.4", "\"damping\": 0.4, \"colour\": 1"))),
            "colour");
}
