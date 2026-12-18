#include "sim/sim.h"
#include "sim/moisture.h"
#include "sim/characters.h"

#include <doctest/doctest.h>

#include <memory>
#include <string>

namespace
{
using World = std::unique_ptr<SimWorld, decltype(&sim_world_destroy)>;

World room(const std::string& materials, const std::string& props, const std::string& air = "{}")
{
    const std::string scene = R"({"id":"test_room","grid":{"cells":[16,10,12],"cell_size_m":0.25},)"
                              R"("heat":{"ambient_c":20},"materials":[)" + materials +
                              R"(],"props":[)" + props + R"(],"air":)" + air + "}";
    return World(sim_world_create_scene(scene.data(), scene.size()), sim_world_destroy);
}

const std::string kMaterials =
    R"({"id":"cloth","capacity_mg":10000,"rate_mg_per_step":8,"wipes":true},)"
    R"({"id":"cold","capacity_mg":10000,"rate_mg_per_step":8,"surface_c":0,"film":true})";
const std::string kCloth =
    R"({"id":"cloth1","material":"cloth","water_mg":1000,"half":[0.1,0.1,0.1],"at":[1,1,1],"static":true})";
const std::string kPane =
    R"({"id":"pane","material":"cold","water_mg":200,"half":[0.1,0.1,0.1],"at":[2,1,1],"static":true})";
} // namespace

TEST_CASE("spill conserves the dose through tilt, catch, slope, wicking and restore")
{
    for (int mode = 0; mode < 5; ++mode)
    {
        auto w = room(kMaterials, kCloth);
        REQUIRE(w);
        SimSpillInput in{0, 0, mode == 0 ? 0 : 1, 250000, 2200, 700, 0, 320000, 1600, 12000};
        if (mode == 2) in.capacity = 20000;
        if (mode == 3) in.lip = 300000;
        if (mode == 4) in.slope = 0;
        const auto initial = sim_world_state_hash(w.get());
        CHECK_FALSE(sim_world_spill(w.get(), 1, &in));
        CHECK(sim_world_state_hash(w.get()) == initial);
        REQUIRE(sim_world_spill(w.get(), SIM_NO_OBJECT, &in));
        sim_world_step(w.get());
        SimSpillState s{};
        REQUIRE(sim_world_spill_read(w.get(), &s));
        CHECK(s.cup == 250000);
        in.tilt = 500;
        in.tray = 1;
        REQUIRE(sim_world_spill(w.get(), SIM_NO_OBJECT, &in));
        for (int i = 0; i < 140; ++i)
            sim_world_step(w.get());
        REQUIRE(sim_world_spill_read(w.get(), &s));
        CHECK(s.cup == 125000);
        CHECK(s.caught == 125000);
        in.tilt = 1000;
        in.tray = 0;
        REQUIRE(sim_world_spill(w.get(), SIM_NO_OBJECT, &in));
        CHECK_FALSE(sim_world_spill(w.get(), SIM_NO_OBJECT, &in));
        World copy(sim_world_clone(w.get()), sim_world_destroy);
        REQUIRE(copy);
        for (int i = 0; i < 360; ++i)
        {
            sim_world_step(w.get());
            sim_world_step(copy.get());
            REQUIRE(sim_world_state_hash(w.get()) == sim_world_state_hash(copy.get()));
            REQUIRE(sim_world_spill_read(w.get(), &s));
            int sum = 0;
            for (int mass : s.grid)
            {
                REQUIRE(mass >= 0);
                sum += mass;
            }
            REQUIRE(sum == s.floor_mg);
            REQUIRE(s.cup + s.stream + s.caught + sum + s.cloth + s.paper == 250000);
        }
        CHECK(s.cup == 0);
        CHECK(s.caught == 125000);
        if (mode == 0 || mode == 2) CHECK(s.paper == 12000);
        if (mode == 1 || mode == 3 || mode == 4) CHECK(s.paper == 0);
        if (mode == 1) CHECK(s.wet[SIM_WICK - 1] > 0);
        if (mode == 2) CHECK(s.cloth == 20000);
        if (mode == 3) CHECK(s.cloth == 0);
    }
}

TEST_CASE("a dry room receives water and latent energy from wet cloth")
{
    auto w = room(kMaterials, kCloth);
    REQUIRE(w);
    const auto energy = sim_world_measure(w.get(), "energy_mj");
    sim_world_step(w.get());
    CHECK(sim_world_measure(w.get(), "air_mg") == 8);
    CHECK(sim_world_measure(w.get(), "towel_mg") == 992);
    CHECK(sim_world_measure(w.get(), "evaporated_mg") == 8);
    CHECK(sim_world_measure(w.get(), "water_mg") == 1000);
    CHECK(sim_world_measure(w.get(), "energy_mj") == energy);
    CHECK(sim_world_measure(w.get(), "temperature_mc:cloth1") < 20000);
    CHECK(sim_world_measure(w.get(), "unknown") == INT64_MIN);
}

TEST_CASE("a cold pane collects vapour and an in-range wipe takes the film")
{
    auto w = room(kMaterials, kCloth + "," + kPane, R"({"humidity_permille":900})");
    REQUIRE(w);
    const auto initial = sim_world_measure(w.get(), "water_mg");
    const float feet[3] = {1.5f, 0.05f, 1.0f};
    const auto player = sim_world_add_character(w.get(), feet);
    sim_world_step(w.get());
    CHECK(sim_world_measure(w.get(), "glass_mg") == 208);
    REQUIRE(sim_world_wipe(w.get(), player) == 1);
    World copy(sim_world_clone(w.get()), sim_world_destroy);
    REQUIRE(copy);
    sim_world_step(w.get());
    sim_world_step(copy.get());
    CHECK(sim_world_measure(w.get(), "wiped_mg") == 208);
    CHECK(sim_world_measure(w.get(), "water_mg") == initial);
    CHECK(sim_world_state_hash(w.get()) == sim_world_state_hash(copy.get()));
}

TEST_CASE("thermal capacity ratio one to three approaches 35 C")
{
    // 0.125 m3 * 96 kg/m3 * 1000 J/(kg K) = 12000 J/K against 30 m3 * 1200 J/(m3 K).
    auto w = room(R"({"id":"block","density_kg_m3":96,"specific_heat_j_kg_k":1000})",
                  R"({"id":"hot","material":"block","half":[0.25,0.25,0.25],"at":[1,1,1],"static":true,"initial_c":80})");
    REQUIRE(w);
    const auto energy = sim_world_measure(w.get(), "energy_mj");
    for (int i = 0; i < 300; ++i)
        sim_world_step(w.get());
    const auto temp = sim_world_measure(w.get(), "temperature_mc:hot");
    CHECK(temp >= 34998);
    CHECK(temp <= 35002);
    CHECK(sim_world_measure(w.get(), "energy_mj") == energy);
}

TEST_CASE("competing films split ten milligrams regardless of registration order")
{
    const std::string left = R"({"id":"a","material":"film","half":[0.1,0.1,0.1],"at":[0.3,0.5,0.5],"static":true})";
    const std::string right = R"({"id":"b","material":"film","half":[0.1,0.1,0.1],"at":[0.7,0.5,0.5],"static":true})";
    for (const auto& props : {left + "," + right, right + "," + left})
    {
        const std::string scene =
            R"({"id":"split","grid":{"cells":[4,4,4],"cell_size_m":0.25},"heat":{"ambient_c":20},)"
            R"("air":{"humidity_permille":1},"materials":[{"id":"film","capacity_mg":100,)"
            R"("rate_mg_per_step":8,"film":true,"surface_c":0}],"props":[)" + props + "]}";
        World w(sim_world_create_scene(scene.data(), scene.size()), sim_world_destroy);
        REQUIRE(w);
        sim_world_step(w.get());
        CHECK(sim_world_measure(w.get(), "holder:a") == 5);
        CHECK(sim_world_measure(w.get(), "holder:b") == 5);
        CHECK(sim_world_measure(w.get(), "air_mg") == 0);
    }
}

TEST_CASE("air model settings change the digest and reject invalid values")
{
    auto regular = room(kMaterials, kCloth);
    auto tuned = room(kMaterials, kCloth, R"({"latent_mj_per_mg":2000})");
    REQUIRE(regular);
    REQUIRE(tuned);
    CHECK(sim_world_state_hash(regular.get()) != sim_world_state_hash(tuned.get()));
    sim_world_step(regular.get());
    sim_world_step(tuned.get());
    CHECK(sim_world_measure(tuned.get(), "temperature_mc:cloth1") >
          sim_world_measure(regular.get(), "temperature_mc:cloth1"));
    CHECK_FALSE(room(kMaterials, kCloth, R"({"latent_mj_per_mg":0})"));
    CHECK_FALSE(room(kMaterials, kCloth, R"({"absorb_permille":1001})"));
    CHECK_FALSE(room(kMaterials, kCloth, R"({"unrecognised":1})"));
}

TEST_CASE("open air tracks exported water and energy")
{
    auto w = room(kMaterials, kCloth, R"({"humidity_permille":500,"open":true,"export_permille":100})");
    REQUIRE(w);
    const auto water = sim_world_measure(w.get(), "water_mg");
    const auto energy = sim_world_measure(w.get(), "energy_mj");
    for (int i = 0; i < 60; ++i)
    {
        sim_world_step(w.get());
        CHECK(sim_world_measure(w.get(), "water_mg") + sim_world_measure(w.get(), "exported_mg") == water);
        CHECK(sim_world_measure(w.get(), "energy_mj") + sim_world_measure(w.get(), "exported_mj") == energy);
    }
    CHECK(sim_world_measure(w.get(), "exported_mg") > 0);
}
