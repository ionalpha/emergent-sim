#include "sim/characters.h"
#include "sim/heater.h"
#include "sim/moisture.h"
#include "sim/sim.h"

#include "support/content.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>

namespace
{
const float kNearHob[3] = {3.15f, 0.05f, 1.2f}; // in front of the counter, inside the hob's reach

// The shipped room with the pan holding `grams` of water, and a cook standing at the hob.
struct Kitchen
{
    simtest::Bundle bundle;
    std::unique_ptr<simtest::Scene> scene;
    SimWorld* world = nullptr;
    SimObjectId cook = SIM_NO_OBJECT;
    SimObjectId hob = SIM_NO_OBJECT;

    explicit Kitchen(int grams)
    {
        bundle = simtest::shippedContent();
        for (std::size_t i = 0; i < bundle.texts.size(); ++i)
        {
            std::string& text = bundle.texts[i];
            const std::string key = "\"contents_g\": 250.0"; // the room's own pan placement
            const auto at = text.find(key);
            if (bundle.kinds[i] == SIM_CONTENT_SCENE && at != std::string::npos)
                text.replace(at, key.size(), "\"contents_g\": " + std::to_string(grams) + ".0");
        }
        scene = std::make_unique<simtest::Scene>(bundle, "room");
        REQUIRE(scene->ptr != nullptr);
        SimWorldDesc desc = sim_scene_world_desc(scene->ptr);
        world = sim_world_create(&desc);
        REQUIRE(world != nullptr);
        cook = sim_world_add_character(world, kNearHob);
        const int32_t n = sim_world_object_count(world);
        for (int32_t i = 0; i < n; ++i)
        {
            const char* p = sim_world_object_prop(world, i);
            SimObjectInfo info{};
            if (p && std::strcmp(p, "hob") == 0 && sim_world_object_info(world, i, &info))
                hob = info.id;
        }
        REQUIRE(hob != SIM_NO_OBJECT);
    }
    ~Kitchen() { sim_world_destroy(world); }
    Kitchen(const Kitchen&) = delete;
    Kitchen& operator=(const Kitchen&) = delete;

    void on()
    {
        REQUIRE(sim_world_input_heater(world, cook, hob, 1) == 1);
    }
    void step(int n = 1)
    {
        for (int i = 0; i < n; ++i)
            sim_world_step(world);
    }
    std::int64_t m(const char* key) const { return sim_world_measure(world, key); }
};

constexpr int kStepsPerSecond = 60;
constexpr double kHobPowerW = 1500.0;
constexpr double kLatentJPerG = 2400.0;  // content/defaults/moisture.json: 2400 mJ per mg
constexpr double kPanAreaM2 = 2.0 * (0.2 * 0.2 + 2.0 * 0.2 * 0.015);
constexpr double kPanCouplingWM2K = 10.0; // content/materials/aluminium
constexpr double kPanDryJPerK = 0.2 * 0.015 * 0.2 * 2700.0 * 897.0;
constexpr double kWaterJPerGK = 4.18;      // content/defaults/moisture.json: 4180 J/(kg K)
constexpr double kFloorWPerK = 0.2 * 0.2 * 2000.0; // pan floor area times content/defaults vessel_wall_w_m2_k
} // namespace

TEST_CASE("boiling a pan dry keeps water and energy exact and pins the temperature")
{
    Kitchen k(250);
    const std::int64_t water0 = k.m("water_mg");
    REQUIRE(k.m("holder:pan") == 250000);
    const std::int64_t balance0 = k.m("energy_mj") - k.m("boundary_mj");
    k.on();

    int boilAt = -1;
    int dryAt = -1;
    std::int64_t peakAir = 0;
    std::int64_t evaporatedByPan = 0;
    std::int64_t peakRh = 0;
    double gapAtBoil = 0.0; // K, metal over water when the water first boils
    double gapBoiling = 0.0; // K, taken with half the water gone
    const std::int64_t rh0 = k.m("humidity_permille");
    for (int tick = 1; tick <= 60 * kStepsPerSecond * 10 && dryAt < 0; ++tick)
    {
        k.step();
        const std::int64_t pan = k.m("holder:pan");
        const std::int64_t t = k.m("water_mc:pan");
        const std::int64_t metal = k.m("temperature_mc:pan");
        CHECK(k.m("water_mg") + k.m("exported_mg") == water0);
        if (tick % 97 == 0 || pan == 0)
            CHECK(k.m("energy_mj") - k.m("boundary_mj") + k.m("exported_mj") == balance0);
        if (pan > 0)
        {
            REQUIRE(t <= 100000);
            REQUIRE(metal >= t - 1); // heat only runs from the metal into the water
        }
        const bool boiling = k.m("boiling:pan") == 1;
        if (boiling && boilAt < 0)
        {
            boilAt = tick;
            gapAtBoil = (metal - t) / 1000.0;
        }
        if (boiling && pan > 125000 && pan < 126500)
            gapBoiling = (metal - t) / 1000.0;
        peakRh = std::max(peakRh, k.m("humidity_permille"));
        if (boiling)
        {
            evaporatedByPan += k.m("evaporated_mg:pan");
            CHECK(k.m("evaporated_mg:pan") >= 0); // a step can hold the water at 100 C with under 1 mg of vapour
            CHECK(k.m("evaporated_mg:pan") <= k.m("evaporated_mg"));
        }
        peakAir = std::max(peakAir, k.m("air_mg"));
        if (pan == 0)
            dryAt = tick;
    }
    REQUIRE(boilAt > 0);
    REQUIRE(dryAt > boilAt);
    CHECK(evaporatedByPan > 240000); // nearly all of it left through the boil, the rest by surface evaporation
    CHECK(k.m("water_mg") == water0);
    CHECK(k.m("boiling:pan") == 1); // the step that took the last water still counts as boiling
    k.step();
    CHECK(k.m("boiling:pan") == 0);
    CHECK(k.m("temperature_mc:pan") > 0);
    CHECK(k.m("air_mg") > 200000);
    MESSAGE("time to 100 C: " << boilAt / double(kStepsPerSecond) << " s, time to dry: "
                              << dryAt / double(kStepsPerSecond) << " s, peak vapour: " << peakAir << " mg");

    // Hand calculation. The hob heats the metal; the metal hands the water G = 80 W/K of its excess
    // over the water, so the water lags. Warming, both warm at r = (P - loss) / (Cm + Cw) and the
    // gap settles at g = Cw r / G. The water reaches 100 C when the energy put in equals what the
    // metal (at 100 C + g) and the water (at 100 C) took up plus the loss to the air through the
    // pan's outside, averaged over the warming. Boiling: the metal climbs until G (T - 100) plus
    // its air loss equals the hob's power, and that flow into the water over the latent heat gives
    // the time.
    const double airC = 16.0;
    const double cm = kPanDryJPerK;
    const double cw = 250.0 * kWaterJPerGK;
    const double h = kPanCouplingWM2K * kPanAreaM2; // W/K from the metal to the air
    double lossWarm = 0.0;
    double gap = 0.0;
    for (int i = 0; i < 8; ++i)
    {
        gap = cw * (kHobPowerW - lossWarm) / ((cm + cw) * kFloorWPerK);
        lossWarm = h * ((100.0 + gap - airC) / 2.0);
    }
    const double warmS = (cm * (100.0 + gap - airC) + cw * (100.0 - airC)) / (kHobPowerW - lossWarm);
    const double gapBoil = (kHobPowerW - h * (100.0 - (airC + 4.0))) / (kFloorWPerK + h); // air warms a few kelvin
    const double boilS = 250.0 * kLatentJPerG / (kFloorWPerK * gapBoil);
    MESSAGE("hand: warm " << warmS << " s, gap " << gap << " K, boil-off " << boilS << " s, boiling gap " << gapBoil << " K");
    CHECK(boilAt / double(kStepsPerSecond) == doctest::Approx(warmS).epsilon(0.05));
    CHECK((dryAt - boilAt) / double(kStepsPerSecond) == doctest::Approx(boilS).epsilon(0.05));
    CHECK(gapAtBoil == doctest::Approx(gap).epsilon(0.15));
    CHECK(gapBoiling == doctest::Approx(gapBoil).epsilon(0.1));
    CHECK(gapAtBoil > 5.0); // the temperature lag is real: the metal is well ahead of the water

    // Humidity. The room's air starts dry. Vapour mass alone does not say how humid it is: the
    // reading is the vapour over what the air can hold at its own temperature. 250 g in this room
    // brings it to about saturation, and the model has no fog or rain, so the reading is not
    // capped: a bigger dose would read above 1000 permille.
    MESSAGE("humidity: start " << rh0 << " permille, peak " << peakRh << " permille");
    CHECK(rh0 < 1000);
    CHECK(peakRh > 900);
    CHECK(peakRh < 1100);

    // Dry, the pan heats past 100 C again and the hob's 250 C limit takes over.
    k.step(60 * kStepsPerSecond * 10);
    const std::int64_t t = k.m("temperature_mc:pan");
    CHECK(t > 100000);
    CHECK(t <= 250000);
    CHECK(k.m("water_mg") == water0);
}

TEST_CASE("the water lags the metal: heat crosses the pan floor at a finite rate")
{
    Kitchen k(250);
    const std::int64_t water0c = k.m("water_mc:pan");
    CHECK(water0c == k.m("temperature_mc:pan"));
    k.on();
    k.step(10 * kStepsPerSecond);
    const double metal = k.m("temperature_mc:pan") / 1000.0;
    const double water = k.m("water_mc:pan") / 1000.0;
    const double start = water0c / 1000.0;
    // After 10 s the metal has taken P t / (Cm + Cw) plus the gap that drives the water: the water
    // has gained less than the metal. Both rise, and the gap is at most Cw / (Cm + Cw) of the rise.
    CHECK(metal > water + 2.0);
    CHECK(water > start + 1.0);
    const double rise = metal - start;
    CHECK(metal - water < rise * 0.9);
    // The water's energy and the metal's together are what the hob gave, less the loss to the air.
    const double given = kHobPowerW * 10.0;
    const double held = kPanDryJPerK * (metal - start) + 250.0 * kWaterJPerGK * (water - start);
    CHECK(held == doctest::Approx(given).epsilon(0.02));
    // Empty, there is no water temperature to read.
    Kitchen empty(0);
    CHECK(empty.m("water_mc:pan") == INT64_MIN);
    CHECK(empty.m("water_mc:nothing") == INT64_MIN);
}

TEST_CASE("a dry pan on the hob reaches the 250 C limit that its own air coupling allows")
{
    Kitchen k(0);
    k.on();
    k.step(60 * kStepsPerSecond * 8);
    const std::int64_t t = k.m("temperature_mc:pan");
    CHECK(t > 245000);
    CHECK(t <= 250000);
    CHECK(k.m("boiling:pan") == 0);
}

TEST_CASE("a pan with water on a cold hob warms slowly and never boils")
{
    Kitchen k(250);
    k.step(60 * kStepsPerSecond);
    CHECK(k.m("boiling:pan") == 0);
    CHECK(k.m("holder:pan") > 249000);
    CHECK(k.m("evaporated_mg:pan") >= 0);
    CHECK(k.m("boiling:nothing") == INT64_MIN);
    CHECK(k.m("evaporated_mg:nothing") == INT64_MIN);
}

TEST_CASE("a snapshot restored mid-boil replays to the same hash")
{
    Kitchen k(250);
    k.on();
    k.step(14000);
    REQUIRE(k.m("boiling:pan") == 1);
    SimWorld* copy = sim_world_clone(k.world);
    REQUIRE(copy != nullptr);
    REQUIRE(sim_world_state_hash(copy) == sim_world_state_hash(k.world));
    for (int i = 0; i < 6000; ++i)
    {
        sim_world_step(k.world);
        sim_world_step(copy);
        if (i % 50 == 0)
            REQUIRE(sim_world_state_hash(copy) == sim_world_state_hash(k.world));
    }
    CHECK(sim_world_measure(copy, "holder:pan") == k.m("holder:pan"));
    CHECK(sim_world_state_hash(copy) == sim_world_state_hash(k.world));
    sim_world_destroy(copy);
}
