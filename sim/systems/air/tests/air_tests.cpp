#include "sim/air.h"
#include "sim/rigid_bodies.h"
#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>
#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
// The shipped content with each (from, to) replaced once, loaded as the room.
std::unique_ptr<simtest::Scene> editedRoom(const std::vector<std::pair<std::string, std::string>>& edits,
                                           simtest::Bundle& bundle)
{
    bundle = simtest::shippedContent();
    for (const auto& [from, to] : edits)
    {
        bool found = false;
        for (auto& text : bundle.texts)
        {
            const auto at = text.find(from);
            if (at != std::string::npos)
            {
                text.replace(at, from.size(), to);
                found = true;
                break;
            }
        }
        REQUIRE(found);
    }
    return std::make_unique<simtest::Scene>(bundle, "room");
}

const float kWick[]{2.74f, 1.073f, 0.44f};
constexpr float kOutlet = 1.2f; // m/s at the rated rotor speed
constexpr float kRated = 40.0f; // rad/s
} // namespace

TEST_CASE("the sweeping head carries the jet across the wick, and a clone stays in step")
{
    simtest::World room(simtest::roomDesc());
    REQUIRE(room.ptr);
    const float smoke[]{2.74f, 1.19f, 0.44f};
    const float behind[]{3.90f, 1.09f, 0.44f};
    float v[3]{};
    SimFan fan{};
    CHECK_FALSE(sim_air_fan(room.ptr, -1, &fan));
    CHECK_FALSE(sim_air_fan(room.ptr, 1, &fan));
    CHECK_FALSE(sim_air_sample(nullptr, kWick, v));
    const float bad[]{0, std::numeric_limits<float>::quiet_NaN(), 0};
    CHECK_FALSE(sim_air_sample(room.ptr, bad, v));
    for (int i = 0; i < 60; ++i)
        sim_world_step(room.ptr);
    auto* copy = sim_world_clone(room.ptr);
    REQUIRE(copy);
    int crossings = 0;
    bool bent = false;
    bool aimed = false;
    for (int i = 60; i < 1200; ++i)
    {
        REQUIRE(sim_air_fan(room.ptr, 0, &fan));
        float other[3]{};
        REQUIRE(sim_air_sample(room.ptr, kWick, v));
        REQUIRE(sim_air_sample(copy, kWick, other));
        CHECK(v[0] == other[0]);
        CHECK(std::abs(v[0]) < 0.5f);
        if (!bent && v[0] < -0.25f)
            ++crossings;
        bent = v[0] < -0.25f;
        // Pointing straight at the wick at full speed, the smoke above it bends too.
        if (i > 360 && fan.direction[0] < -0.999f)
        {
            aimed = true;
            CHECK(v[0] < -0.30f);
            REQUIRE(sim_air_sample(room.ptr, smoke, v));
            CHECK(v[0] < -0.15f);
        }
        REQUIRE(sim_air_sample(room.ptr, behind, v));
        CHECK(v[0] == 0);
        sim_world_step(copy);
        sim_world_step(room.ptr);
        CHECK(sim_world_state_hash(copy) == sim_world_state_hash(room.ptr));
    }
    CHECK(aimed);
    CHECK(crossings >= 3);
    sim_world_destroy(copy);
}

TEST_CASE("the jet follows the rotor's measured speed up and down")
{
    simtest::World room(simtest::roomDesc());
    REQUIRE(room.ptr);
    SimFan fan{};
    sim_world_step(room.ptr);
    REQUIRE(sim_air_fan(room.ptr, 0, &fan));
    CHECK(fan.outlet_m_s < 0.1f * kOutlet);
    for (int i = 0; i < 360; ++i)
        sim_world_step(room.ptr);
    REQUIRE(sim_air_fan(room.ptr, 0, &fan));
    CHECK(fan.rotor_rad_s == doctest::Approx(kRated).epsilon(0.05));
    CHECK(fan.outlet_m_s == doctest::Approx(kOutlet * std::fabs(fan.rotor_rad_s) / kRated));

    SimDrive rotor{};
    REQUIRE(sim_world_drive(room.ptr, 1, &rotor));
    REQUIRE(sim_world_input_drive(room.ptr, SIM_NO_OBJECT, rotor.body, 0) == 1);
    for (int i = 0; i < 30; ++i)
        sim_world_step(room.ptr);
    REQUIRE(sim_air_fan(room.ptr, 0, &fan));
    CHECK(fan.outlet_m_s > 0.5f * kOutlet); // still coasting
    for (int i = 0; i < 1200; ++i)
        sim_world_step(room.ptr);
    REQUIRE(sim_air_fan(room.ptr, 0, &fan));
    CHECK(fan.outlet_m_s < 0.03f * kOutlet);
    float v[3]{};
    REQUIRE(sim_air_sample(room.ptr, kWick, v));
    CHECK(std::fabs(v[0]) < 0.02f);
}

TEST_CASE("a fan whose motor starts off leaves still air at the wick")
{
    simtest::Bundle bundle;
    auto scene = editedRoom({{"\"on\": true,\n        \"switch\"", "\"on\": false,\n        \"switch\""}}, bundle);
    REQUIRE(scene->ptr);
    simtest::World room(sim_scene_world_desc(scene->ptr));
    REQUIRE(room.ptr);
    for (int i = 0; i < 90; ++i)
        sim_world_step(room.ptr);
    float v[3]{};
    REQUIRE(sim_air_sample(room.ptr, kWick, v));
    CHECK(std::fabs(v[0]) < 1e-3f);
    SimFan fan{};
    REQUIRE(sim_air_fan(room.ptr, 0, &fan));
    CHECK(fan.outlet_m_s < 1e-3f);
}

TEST_CASE("a fan rotor that no motor turns is refused")
{
    simtest::Bundle bundle;
    auto scene = editedRoom({{",\n        \"geared_to\": \"fan_rotor\"", ""},
                             {"\"friction_n_m\": 0.02,\n      \"motor\": {\n        \"mode\": \"speed\",\n"
                              "        \"speed_rad_s\": 40,\n        \"max_torque_n_m\": 0.12,\n"
                              "        \"on\": true,\n        \"switch\": { \"reach_m\": 1.5 },\n"
                              "        \"powered_by\": \"fan_base\"\n      }",
                              "\"friction_n_m\": 0.02"}},
                            bundle);
    REQUIRE(scene->ptr);
    SimWorldDesc desc = sim_scene_world_desc(scene->ptr);
    simtest::World room(desc);
    CHECK(room.ptr == nullptr);
}
