#include "sim/characters.h"
#include "sim/rigid_bodies.h"
#include "sim/scene.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>

using simtest::World;

// The shipped room's fan: a head on a sweeping hinge (drive 0) carrying a rotor on a speed motor
// (drive 1), rated at 40 rad/s.
namespace
{
constexpr int kSweep = 0;
constexpr int kRotor = 1;
constexpr float kRated = 40.0f;

SimDrive driveOf(const World& w, int index)
{
    SimDrive d{};
    REQUIRE(sim_world_drive(w.ptr, index, &d) == 1);
    return d;
}

void run(const World& w, int steps)
{
    for (int i = 0; i < steps; ++i)
        sim_world_step(w.ptr);
}

// The shipped content with one piece of text replaced, loaded as the room. Fails the test if the
// text is not found, so a test never passes against content it did not change.
struct EditedRoom
{
    EditedRoom(const std::string& from, const std::string& to)
    {
        bundle = simtest::shippedContent();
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
        scene = std::make_unique<simtest::Scene>(bundle, "room");
    }
    simtest::Bundle bundle;
    std::unique_ptr<simtest::Scene> scene;
};
} // namespace

TEST_CASE("a motor brings its rotor up to speed over time, not at once")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr);
    sim_world_step(w.ptr);
    const SimDrive first = driveOf(w, kRotor);
    CHECK(first.on == 1);
    CHECK(first.target == kRated);
    CHECK(std::fabs(first.speed) < 0.1f * kRated);
    run(w, 60);
    const float oneSecond = std::fabs(driveOf(w, kRotor).speed);
    CHECK(oneSecond > std::fabs(first.speed));
    CHECK(oneSecond < 0.95f * kRated);
    run(w, 300);
    CHECK(driveOf(w, kRotor).speed == doctest::Approx(kRated).epsilon(0.05));
}

TEST_CASE("a rotor switched off coasts down instead of stopping dead")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr);
    run(w, 360);
    const SimDrive running = driveOf(w, kRotor);
    REQUIRE(running.speed == doctest::Approx(kRated).epsilon(0.05));
    REQUIRE(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, running.body, 0) == 1);
    run(w, 30);
    const SimDrive coasting = driveOf(w, kRotor);
    CHECK(coasting.on == 0);
    CHECK(coasting.speed > 0.5f * running.speed);
    CHECK(coasting.speed < running.speed);
    run(w, 900);
    CHECK(std::fabs(driveOf(w, kRotor).speed) < 1.0f);

    // Back on, it spins up again from rest.
    REQUIRE(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, running.body, 1) == 1);
    run(w, 360);
    CHECK(driveOf(w, kRotor).speed == doctest::Approx(kRated).epsilon(0.05));
}

TEST_CASE("the head sweeps between the ends of its range and turns back at each")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr);
    float low = 0.0f;
    float high = 0.0f;
    int reversals = 0;
    float last = 0.0f;
    int direction = 0;
    for (int i = 0; i < 900; ++i)
    {
        sim_world_step(w.ptr);
        const float angle = driveOf(w, kSweep).angle;
        CHECK(angle > -0.72f);
        CHECK(angle < 0.72f);
        low = std::min(low, angle);
        high = std::max(high, angle);
        const int now = angle > last + 1e-4f ? 1 : (angle < last - 1e-4f ? -1 : direction);
        if (direction != 0 && now != direction)
            ++reversals;
        direction = now;
        last = angle;
    }
    CHECK(high > 0.5f);
    CHECK(low < -0.5f);
    CHECK(reversals >= 2);
}

TEST_CASE("with the rotor stopped, the geared sweep stops too")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr);
    run(w, 240);
    REQUIRE(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, driveOf(w, kRotor).body, 0) == 1);
    run(w, 1200);
    REQUIRE(std::fabs(driveOf(w, kRotor).speed) < 1.0f);
    const float before = driveOf(w, kSweep).angle;
    run(w, 120);
    CHECK(std::fabs(driveOf(w, kSweep).angle - before) < 0.02f);
}

TEST_CASE("a plate in the rotor's path stalls it")
{
    // A static hob plate under the hub, inside the circle the rotor's corners sweep but clear of
    // the rotor as placed, so the rotor turns a little and then jams.
    EditedRoom room("{ \"prop\": \"wall_socket\", \"at\": [3.6, 1.15, 0.006] }",
                    "{ \"prop\": \"wall_socket\", \"at\": [3.6, 1.15, 0.006] },\n    { \"prop\": \"hob\", \"at\": [3.37, 0.985, 0.44] }");
    REQUIRE(room.scene->ptr);
    World blocked(sim_scene_world_desc(room.scene->ptr));
    World free(simtest::roomDesc());
    REQUIRE(blocked.ptr);
    REQUIRE(free.ptr);
    run(blocked, 360);
    run(free, 360);
    CHECK(driveOf(free, kRotor).speed == doctest::Approx(kRated).epsilon(0.05));
    CHECK(std::fabs(driveOf(blocked, kRotor).speed) < 0.1f * kRated);
    CHECK(std::fabs(driveOf(blocked, kRotor).angle) < 1.6f);
}

TEST_CASE("a clone taken mid-spin steps identically")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr);
    run(w, 45);
    REQUIRE(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, driveOf(w, kRotor).body, 0) == 1);
    SimWorld* copy = sim_world_clone(w.ptr);
    REQUIRE(copy);
    CHECK(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    for (int i = 0; i < 600; ++i)
    {
        if (i == 200)
        {
            const SimDrive d = driveOf(w, kRotor);
            REQUIRE(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, d.body, 1) == 1);
            REQUIRE(sim_world_input_drive(copy, SIM_NO_OBJECT, d.body, 1) == 1);
        }
        sim_world_step(w.ptr);
        sim_world_step(copy);
        REQUIRE(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    }
    SimDrive a{};
    SimDrive b{};
    REQUIRE(sim_world_drive(copy, kRotor, &b) == 1);
    a = driveOf(w, kRotor);
    CHECK(a.speed == b.speed);
    CHECK(a.angle == b.angle);
    sim_world_destroy(copy);
}

TEST_CASE("a drive's state is part of the state hash")
{
    World a(simtest::roomDesc());
    World b(simtest::roomDesc());
    REQUIRE(a.ptr);
    REQUIRE(b.ptr);
    run(a, 10);
    run(b, 10);
    REQUIRE(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    REQUIRE(sim_world_input_drive(a.ptr, SIM_NO_OBJECT, driveOf(a, kRotor).body, 0) == 1);
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
    sim_world_step(a.ptr);
    sim_world_step(b.ptr);
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
    CHECK(sim_world_system_hash(a.ptr, "rigid_bodies") != sim_world_system_hash(b.ptr, "rigid_bodies"));
}

TEST_CASE("drive inputs are validated")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr);
    const SimDrive rotor = driveOf(w, kRotor);
    const SimDrive sweep = driveOf(w, kSweep);
    SimDrive none{};
    CHECK(sim_world_drive(w.ptr, 2, &none) == 0);
    CHECK(sim_world_drive(w.ptr, -1, &none) == 0);
    CHECK(sim_world_drive(nullptr, 0, &none) == 0);
    CHECK(sim_world_drive(w.ptr, 0, nullptr) == 0);
    CHECK(sim_world_input_drive(nullptr, SIM_NO_OBJECT, rotor.body, 0) == 0);
    CHECK(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, rotor.body, 2) == 0);
    CHECK(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, 1, 0) == 0); // a wall: no motor turns it
    CHECK(sim_world_input_drive(w.ptr, SIM_NO_OBJECT, 1u << 24, 0) == 0);
    CHECK(sim_world_input_drive(w.ptr, rotor.body, rotor.body, 0) == 0); // only a character acts

    const float near[3] = {3.0f, 0.0f, 1.0f};
    const SimObjectId person = sim_world_add_character(w.ptr, near);
    REQUIRE(person != SIM_NO_OBJECT);
    CHECK(sim_world_input_drive(w.ptr, person, sweep.body, 0) == 0); // the sweep has no switch
    CHECK(sim_world_input_drive(w.ptr, person, rotor.body, 0) == 1);
    sim_world_step(w.ptr);
    CHECK(driveOf(w, kRotor).on == 0);

    // Out of reach the switch is queued but changes nothing.
    const float far[3] = {0.5f, 0.0f, 2.5f};
    const SimObjectId distant = sim_world_add_character(w.ptr, far);
    REQUIRE(distant != SIM_NO_OBJECT);
    CHECK(sim_world_input_drive(w.ptr, distant, rotor.body, 1) == 1);
    sim_world_step(w.ptr);
    CHECK(driveOf(w, kRotor).on == 0);
}

TEST_CASE("bad joints are refused with the field named")
{
    const struct
    {
        const char* from;
        const char* to;
        const char* field;
    } cases[] = {
        {"\"b\": \"fan_head\"", "\"b\": \"fan_lid\"", "joints[0].b"},
        {"\"a\": \"fan_base\"", "\"a\": \"world\", \"extra\": 1", "joints[0].extra"},
        {"\"b\": \"fan_head\"", "\"b\": \"world\"", "joints[0].b"},
        {"\"range_rad\": [-0.6, 0.6]", "\"range_rad\": [-0.6, 0.8]", "joints[0].motor.range_rad"},
        {"\"range_rad\": [-0.6, 0.6]", "\"range_rad\": [0.6, -0.6]", "joints[0].motor.range_rad"},
        {"\"speed_rad_s\": 40", "\"speed_rad_s\": 60", "joints[1].motor.speed_rad_s"},
        {"\"geared_to\": \"fan_rotor\"", "\"geared_to\": \"fan_head\"", "joints[0].motor.geared_to"},
        {"\"axis\": [0, 1, 0],\n      \"limits_rad\"", "\"axis\": [0, 0, 0],\n      \"limits_rad\"", "joints[0].axis"},
        {"\"mode\": \"sweep\"", "\"mode\": \"spin\"", "joints[0].motor.mode"},
        {"\"name\": \"fan_head\"", "\"name\": \"fan_base\"", "name"},
    };
    for (const auto& c : cases)
    {
        INFO(c.to);
        EditedRoom room(c.from, c.to);
        CHECK(room.scene->ptr == nullptr);
        CHECK_MESSAGE(room.scene->error.find(c.field) != std::string::npos, c.to, ": ", room.scene->error);
    }
}
