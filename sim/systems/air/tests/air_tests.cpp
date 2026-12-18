#include "sim/air.h"
#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>
#include <cmath>
#include <limits>

TEST_CASE("two fan cycles cross the wick four times and a snapshot resumes mid-sweep")
{
    simtest::World room(simtest::roomDesc());
    const float wick[]{2.74f, 1.073f, 0.44f};
    const float smoke[]{2.74f, 1.19f, 0.44f};
    const float behind[]{3.90f, 1.09f, 0.44f};
    float v[3]{};
    SimFan fan{};
    CHECK_FALSE(sim_air_fan(room.ptr, -1, &fan));
    CHECK_FALSE(sim_air_sample(nullptr, wick, v));
    const float bad[]{0, std::numeric_limits<float>::quiet_NaN(), 0};
    CHECK_FALSE(sim_air_sample(room.ptr, bad, v));
    for (int i = 0; i < 60; ++i)
        sim_world_step(room.ptr);
    auto* copy = sim_world_clone(room.ptr);
    REQUIRE(copy);
    float last = -1;
    int crossings = 0;
    bool bent = false;
    for (int i = 60; i < 780; ++i)
    {
        REQUIRE(sim_air_fan(room.ptr, 0, &fan));
        CHECK(fan.turns != last);
        last = fan.turns;
        float other[3]{};
        REQUIRE(sim_air_sample(room.ptr, wick, v));
        REQUIRE(sim_air_sample(copy, wick, other));
        CHECK(v[0] == other[0]);
        CHECK(std::abs(v[0]) < 0.5f);
        if (!bent && v[0] < -0.25f)
            ++crossings;
        bent = v[0] < -0.25f;
        if (i % 180 == 90)
        {
            CHECK(fan.direction[0] < -0.999f);
            CHECK(v[0] < -0.30f);
            REQUIRE(sim_air_sample(room.ptr, smoke, v));
            CHECK(v[0] < -0.20f);
        }
        if (i % 180 == 0)
            CHECK(v[0] == 0);
        REQUIRE(sim_air_sample(room.ptr, behind, v));
        CHECK(v[0] == 0);
        sim_world_step(copy);
        sim_world_step(room.ptr);
        CHECK(sim_world_state_hash(copy) == sim_world_state_hash(room.ptr));
    }
    CHECK(crossings == 4);
    sim_world_destroy(copy);
}

TEST_CASE("a stationary rotor leaves still air at the crossing")
{
    auto bundle = simtest::shippedContent();
    const std::string key = "\"speed_m_s\": 1.2";
    for (auto& file : bundle.texts)
    {
        const auto pos = file.find(key);
        if (pos != std::string::npos)
            file.replace(pos, key.size(), "\"speed_m_s\": 0");
    }
    simtest::Scene scene(bundle, "room");
    REQUIRE(scene.ptr);
    simtest::World room(sim_scene_world_desc(scene.ptr));
    for (int i = 0; i < 90; ++i)
        sim_world_step(room.ptr);
    const float wick[]{2.74f, 1.073f, 0.44f};
    float v[3]{};
    REQUIRE(sim_air_sample(room.ptr, wick, v));
    CHECK(v[0] == 0.0f);
    SimFan fan{};
    REQUIRE(sim_air_fan(room.ptr, 0, &fan));
    CHECK(fan.turns == 0.0f);
}
