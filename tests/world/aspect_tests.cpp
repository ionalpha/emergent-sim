// Aspects: the named blocks under "aspects" in a prop.json. These tests reach the loader's C++
// side directly so they can register an aspect no system owns, which the C API cannot do.

#include "scene/aspects.hpp"      // guard: allow hosts-public (registers a test-only aspect)
#include "scene/scene.hpp"        // guard: allow hosts-public (loads with that registry)
#include "sim/scene.h"
#include "sim/sim.h"
#include "world/aspect_slots.hpp" // guard: allow hosts-public (slot lookup has no C API)

#include <doctest/doctest.h>

#include <cstring>
#include <string>
#include <vector>

using sim::scene::AspectInfo;
using sim::scene::AspectRead;
using sim::scene::AspectRegistry;

namespace
{
const char* const kMaterial = R"({
  "id": "m",
  "source": "test fixture",
  "licence": "CC0-1.0",
  "physical": { "density": 500.0, "friction": 0.5, "restitution": 0.2 }
})";

const char* const kBody = R"("body": {
      "static": false,
      "continuous": false,
      "collision": [{ "box": { "half": [0.1, 0.1, 0.1] } }],
      "convex_radius": 0.01
    })";

const char* const kScene = R"({
  "id": "s",
  "grid": { "cells": [4, 4, 4], "cell_size": 0.5 },
  "heat": { "ambient": 20.0, "conductivity": 1, "divisor": 8 },
  "physics": { "gravity": [0.0, -9.81, 0.0], "foreign_material": "m" },
  "place": [{ "prop": "PLACED", "at": [1.0, 1.0, 1.0] }]
})";

// The data a probe block stores: one number, as an aspect's plain bytes.
struct ProbeData
{
    float level = 0.0f;
};

// `probe`: { "level": (0, 10] }. Owned by no system; registered only by these tests.
bool readProbe(AspectRead& in)
{
    sim::scene::Reader r(in.block, in.where, in.error);
    double d = 0.0;
    ProbeData out;
    if (r.number("level", 0.0, 10.0, true, d))
        out.level = static_cast<float>(d);
    if (!r.finish())
        return false;
    sim::scene::putAspect(in.bytes, out);
    return true;
}

// Every system's aspects, the host's, and the test-only `probe`.
AspectRegistry withProbe()
{
    AspectRegistry r;
    sim::scene::registerSystemAspects(r);
    r.beginOwner("probe_test", {"probe"});
    AspectInfo probe;
    probe.name = "probe";
    probe.read = &readProbe;
    r.add(probe);
    r.endOwner();
    sim::scene::registerHostAspects(r);
    REQUIRE_MESSAGE(r.error().empty(), r.error());
    return r;
}

struct Loaded
{
    bool ok = false;
    std::string error;
    sim::scene::Scene scene;
};

// Loads scene "s", placing `placed`, from the material, the scene and `props`.
Loaded load(const std::vector<std::string>& props, const std::string& placed, const AspectRegistry* registry)
{
    std::string scene = kScene;
    scene.replace(scene.find("PLACED"), 6, placed);
    std::vector<sim::scene::File> files;
    files.push_back({SIM_CONTENT_MATERIAL, kMaterial});
    for (const std::string& p : props)
        files.push_back({SIM_CONTENT_PROP, p});
    files.push_back({SIM_CONTENT_SCENE, scene});
    Loaded out;
    out.ok = registry ? sim::scene::load(files, "s", out.scene, out.error, *registry)
                      : sim::scene::load(files, "s", out.scene, out.error);
    return out;
}

std::string prop(const std::string& id, const std::string& rest)
{
    return R"({ "id": ")" + id + R"(", )" + rest + " }";
}

const sim::scene::Prop& propNamed(const sim::scene::Scene& s, const std::string& id)
{
    for (const sim::scene::Prop& p : s.props)
        if (p.id == id)
            return p;
    FAIL("no prop " << id);
    return s.props.front();
}

float probeLevel(const sim::scene::Prop& p)
{
    std::size_t size = 0;
    const std::uint8_t* data = p.aspect(sim::scene::aspectId("probe"), &size);
    ProbeData d;
    REQUIRE(sim::scene::aspectCopy(data, size, d));
    return d.level;
}

void refusedNaming(const Loaded& l, const std::string& mentions)
{
    INFO("error was: ", l.error);
    CHECK_FALSE(l.ok);
    CHECK(l.error.find(mentions) != std::string::npos);
}
} // namespace

TEST_CASE("an aspect a new system registers loads with no change to the loader")
{
    const AspectRegistry registry = withProbe();
    const Loaded l = load({prop("p", R"("material": "m", "aspects": { )" + std::string(kBody) +
                                         R"(, "probe": { "level": 3.5 } })")},
                          "p", &registry);
    REQUIRE_MESSAGE(l.ok, l.error);
    CHECK(probeLevel(propNamed(l.scene, "p")) == doctest::Approx(3.5f));
    // The owner's list of placements is how its system finds its rows without scanning the scene.
    const std::vector<std::uint32_t>* users = l.scene.placementsWith(sim::scene::aspectId("probe"));
    REQUIRE(users != nullptr);
    CHECK(users->size() == 1);
}

TEST_CASE("an aspect no system owns is refused with its name")
{
    const Loaded l = load({prop("p", R"("material": "m", "aspects": { )" + std::string(kBody) +
                                         R"(, "probe": { "level": 3.5 } })")},
                          "p", nullptr);
    refusedNaming(l, "prop p.aspects.probe");
}

TEST_CASE("a bad field inside an aspect is refused with the field named by its owner")
{
    const AspectRegistry registry = withProbe();
    SUBCASE("out of range")
    {
        refusedNaming(load({prop("p", R"("material": "m", "aspects": { )" + std::string(kBody) +
                                          R"(, "probe": { "level": 11 } })")},
                           "p", &registry),
                      "aspects.probe.level");
    }
    SUBCASE("a key the aspect does not have")
    {
        refusedNaming(load({prop("p", R"("material": "m", "aspects": { )" + std::string(kBody) +
                                          R"(, "probe": { "level": 1, "lvel": 2 } })")},
                           "p", &registry),
                      "aspects.probe.lvel");
    }
    SUBCASE("a required aspect missing")
    {
        refusedNaming(load({prop("p", R"("material": "m", "aspects": { "probe": { "level": 1 } })")}, "p", &registry),
                      "body");
    }
}

TEST_CASE("extends: a prop takes its base's material and aspects and replaces whole blocks it names")
{
    const AspectRegistry registry = withProbe();
    const std::string base =
        prop("base", R"("material": "m", "aspects": { )" + std::string(kBody) + R"(, "probe": { "level": 1 } })");
    SUBCASE("inherits everything it does not name")
    {
        const Loaded l = load({base, prop("child", R"("extends": "base")")}, "child", &registry);
        REQUIRE_MESSAGE(l.ok, l.error);
        const sim::scene::Prop& child = propNamed(l.scene, "child");
        CHECK(probeLevel(child) == doctest::Approx(1.0f));
        CHECK(child.half.x == doctest::Approx(0.1f));
        REQUIRE(child.material < l.scene.materials.size());
        CHECK(l.scene.materials[child.material].id == "m");
    }
    SUBCASE("its own block replaces the base's block of that name")
    {
        const Loaded l =
            load({base, prop("child", R"("extends": "base", "aspects": { "probe": { "level": 7 } })")}, "child", &registry);
        REQUIRE_MESSAGE(l.ok, l.error);
        CHECK(probeLevel(propNamed(l.scene, "child")) == doctest::Approx(7.0f));
        // The block came from the child alone: the body is still the base's.
        CHECK(propNamed(l.scene, "child").half.x == doctest::Approx(0.1f));
    }
    SUBCASE("a chain of bases resolves from the nearest")
    {
        const Loaded l = load({base, prop("mid", R"("extends": "base", "aspects": { "probe": { "level": 4 } })"),
                               prop("leaf", R"("extends": "mid")")},
                              "leaf", &registry);
        REQUIRE_MESSAGE(l.ok, l.error);
        CHECK(probeLevel(propNamed(l.scene, "leaf")) == doctest::Approx(4.0f));
    }
    SUBCASE("a base that does not exist is refused")
    {
        refusedNaming(load({prop("child", R"("extends": "nobody")")}, "child", &registry), "prop child.extends");
    }
    SUBCASE("a cycle is refused and the cycle is named")
    {
        const Loaded l = load({prop("a", R"("extends": "b")"), prop("b", R"("extends": "a")")}, "a", &registry);
        refusedNaming(l, "forms a cycle");
    }
}

TEST_CASE("the registry refuses owners that break its rules")
{
    const auto misuse = [](auto&& steps) {
        AspectRegistry r;
        steps(r);
        return r.error();
    };
    AspectInfo probe;
    probe.name = "probe";
    probe.read = &readProbe;

    CHECK(misuse([&](AspectRegistry& r) { r.add(probe); }).find("outside an owner") != std::string::npos);
    CHECK(misuse([&](AspectRegistry& r) {
              r.beginOwner("a", {"other"});
              r.add(probe);
          }).find("without declaring it") != std::string::npos);
    CHECK(misuse([&](AspectRegistry& r) {
              r.beginOwner("a", {"probe"});
              r.add(probe);
              r.add(probe);
          }).find("twice") != std::string::npos);
    CHECK(misuse([&](AspectRegistry& r) {
              r.beginOwner("a", {"probe"});
              r.endOwner();
          }).find("never registered") != std::string::npos);
    CHECK(misuse([&](AspectRegistry& r) {
              r.beginOwner("a", {"probe"});
              r.add(probe);
              r.endOwner();
              r.beginOwner("b", {"probe"});
              r.add(probe);
              r.endOwner();
          }).find("already owned by 'a'") != std::string::npos);
    CHECK(misuse([&](AspectRegistry& r) {
              AspectInfo nameless;
              nameless.read = &readProbe;
              r.beginOwner("a", {"probe"});
              r.add(nameless);
          }).find("no name or no read function") != std::string::npos);
    // The shipped registry follows every rule.
    CHECK(sim::scene::defaultAspects().error().empty());
}

TEST_CASE("an object's aspect row is one array read, and objects without the aspect have none")
{
    sim::AspectSlots slots;
    // Objects 2, 5 and 9 of ten carry the aspect, in that order.
    slots.build({2, 5, 9}, 10);
    CHECK(slots.objectCount() == 10);
    CHECK(slots.slotOf(2) == 0);
    CHECK(slots.slotOf(5) == 1);
    CHECK(slots.slotOf(9) == 2);
    for (std::size_t i : {0u, 1u, 3u, 4u, 6u, 7u, 8u})
        CHECK(slots.slotOf(i) == sim::AspectSlots::kNone);
    // An object added after the slots were built, and an index past the table, have no row.
    CHECK(slots.slotOf(10) == sim::AspectSlots::kNone);
    CHECK(slots.slotOf(1000000) == sim::AspectSlots::kNone);
}
