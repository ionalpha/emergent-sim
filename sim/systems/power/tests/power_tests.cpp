#include "sim/air.h"
#include "sim/characters.h"
#include "sim/power.h"
#include "sim/rigid_bodies.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>

using simtest::Bundle;
using simtest::World;

namespace
{
// Beside the counter, within reach of the plug on the wall above it.
const float kByCounter[3] = {3.6f, 0.05f, 1.0f};

SimObjectId idOfProp(const SimWorld* w, const char* prop, int nth = 0)
{
    for (int32_t i = 0; i < sim_world_object_count(w); ++i)
    {
        const char* p = sim_world_object_prop(w, i);
        SimObjectInfo info{};
        if (p && std::strcmp(p, prop) == 0 && sim_world_object_info(w, i, &info) && nth-- == 0)
            return info.id;
    }
    return SIM_NO_OBJECT;
}

void steps(SimWorld* w, int n)
{
    for (int i = 0; i < n; ++i)
        sim_world_step(w);
}

SimCable cable(const SimWorld* w, int index = 0)
{
    SimCable c{};
    REQUIRE(sim_world_cable(w, index, &c) == 1);
    return c;
}

// rad/s: how fast the fan's rotor turns. Its motor is the room's second drive, after the head's sweep.
float rotor(const SimWorld* w)
{
    SimDrive d{};
    REQUIRE(sim_world_drive(w, 1, &d) == 1);
    return std::fabs(d.speed);
}

// The widest gap between the ends of neighbouring cord links (each link's local +y points toward
// the socket), in metres. A cord in one piece keeps this near zero.
float widestCordGap(const SimWorld* w, const SimCable& c)
{
    int32_t first = -1;
    for (int32_t k = 0; k < sim_world_object_count(w); ++k)
    {
        SimObjectInfo info{};
        if (sim_world_object_info(w, k, &info) == 1 && info.id == c.first_link)
            first = k;
    }
    REQUIRE(first >= 0);
    auto end = [&](int32_t k, float sign, float out[3]) {
        SimObjectInfo info{};
        float p[3]{}, q[4]{};
        sim_world_object_info(w, k, &info);
        sim_world_object_pose(w, k, p, q);
        // q * (0, h, 0) * q^-1, expanded.
        const float h = sign * info.extents[1];
        const float x = q[0], y = q[1], z = q[2], s = q[3];
        out[0] = p[0] + h * 2.0f * (x * y - s * z);
        out[1] = p[1] + h * (1.0f - 2.0f * (x * x + z * z));
        out[2] = p[2] + h * 2.0f * (y * z + s * x);
    };
    float widest = 0.0f;
    for (int32_t i = 0; i + 1 < c.links; ++i)
    {
        float a[3], b[3];
        end(first + i, 1.0f, a);
        end(first + i + 1, -1.0f, b);
        const float d = std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
        widest = std::max(widest, d);
    }
    return widest;
}

void replaceAll(Bundle& b, const std::string& from, const std::string& to)
{
    bool found = false;
    for (auto& text : b.texts)
        for (auto at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
        {
            text.replace(at, from.size(), to);
            found = true;
        }
    if (!found)
        FAIL("no file holds ", from);
}

void replace(Bundle& b, const std::string& from, const std::string& to)
{
    for (auto& text : b.texts)
    {
        const auto at = text.find(from);
        if (at != std::string::npos)
        {
            text.replace(at, from.size(), to);
            return;
        }
    }
    FAIL("no file holds ", from);
}

// The shipped room with its scene text edited; the world lives as long as this does.
struct Variant
{
    Bundle bundle = simtest::shippedContent();
    std::unique_ptr<simtest::Scene> scene;
    std::unique_ptr<World> world;

    void load()
    {
        scene = std::make_unique<simtest::Scene>(bundle, "room");
        REQUIRE_MESSAGE(scene->ptr != nullptr, scene->error);
        world = std::make_unique<World>(sim_scene_world_desc(scene->ptr));
    }
};
} // namespace

TEST_CASE("the room's fan starts plugged into the wall socket and gets all it asks")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_cable_count(w.ptr) == 1);
    const SimCable c = cable(w.ptr);
    CHECK(c.seated == 1);
    CHECK(c.appliance == idOfProp(w.ptr, "fan_base"));
    CHECK(c.socket == idOfProp(w.ptr, "wall_socket"));
    CHECK(c.plug == idOfProp(w.ptr, "plug"));
    CHECK(c.links == 16);
    CHECK(widestCordGap(w.ptr, c) < 0.005f);
    SimObjectInfo link{};
    REQUIRE(sim_world_object_info(w.ptr, sim_world_object_count(w.ptr) - 17, &link) == 1);
    CHECK(link.id == c.first_link);
    CHECK(link.kind == SIM_OBJECT_CHAIN_LINK);

    REQUIRE(sim_world_power_port_count(w.ptr) == 2);
    SimPowerPort motor{}, outlet{};
    REQUIRE(sim_world_power_port(w.ptr, 0, &motor) == 1);
    REQUIRE(sim_world_power_port(w.ptr, 1, &outlet) == 1);
    CHECK(motor.role == SIM_POWER_LOAD);
    CHECK(motor.watts == 45);
    CHECK(motor.delivered == 45);
    CHECK(outlet.role == SIM_POWER_SOURCE);
    CHECK(outlet.delivered == 45);
    CHECK(motor.network == outlet.network);
    CHECK(sim_world_power_supply(w.ptr, c.appliance) == SIM_POWER_FULL);
    CHECK(sim_world_power_supply(w.ptr, c.socket) == -1); // a socket has no load

    // Two seconds of a fan sitting on the counter: the cord holds, nothing pulls the plug, and the
    // powered rotor comes up to speed.
    steps(w.ptr, 120);
    CHECK(cable(w.ptr).seated == 1);
    CHECK(sim_world_power_supply(w.ptr, c.appliance) == SIM_POWER_FULL);
    CHECK(rotor(w.ptr) > 25.0f);
}

TEST_CASE("pulling the plug stops the fan; seating it again starts it")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kByCounter);
    const SimCable c = cable(w.ptr);
    steps(w.ptr, 150);
    const float running = rotor(w.ptr);
    REQUIRE(running > 25.0f);

    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 0) == 1);
    sim_world_step(w.ptr);
    CHECK(cable(w.ptr).seated == 0);
    CHECK(sim_world_power_supply(w.ptr, c.appliance) == 0);
    SimPowerPort motor{}, outlet{};
    REQUIRE(sim_world_power_port(w.ptr, 0, &motor) == 1);
    REQUIRE(sim_world_power_port(w.ptr, 1, &outlet) == 1);
    CHECK(motor.delivered == 0);
    CHECK(outlet.delivered == 0);
    CHECK(motor.network != outlet.network);

    // Unpowered, the rotor coasts down against its hinge friction rather than stopping at once.
    sim_world_step(w.ptr);
    CHECK(rotor(w.ptr) > 0.8f * running);
    steps(w.ptr, 300);
    CHECK(rotor(w.ptr) < 0.5f * running);

    // The plug lies within seat_m of the socket, so it can go back in. It is carried there at
    // seat_speed_m_s (0.6) and is not connected until it arrives.
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 1) == 1);
    sim_world_step(w.ptr);
    CHECK(cable(w.ptr).seated == 0);
    CHECK(cable(w.ptr).seating == 1);
    CHECK(sim_world_power_supply(w.ptr, c.appliance) == 0);
    int carried = 1;
    while (cable(w.ptr).seating == 1 && carried < 60)
    {
        // On the way the cord follows the plug.
        CHECK(widestCordGap(w.ptr, c) < 0.005f);
        sim_world_step(w.ptr);
        ++carried;
    }
    CHECK(carried > 1);
    CHECK(carried < 60);
    CHECK(cable(w.ptr).seated == 1);
    CHECK(cable(w.ptr).seating == 0);
    CHECK(sim_world_power_supply(w.ptr, c.appliance) == SIM_POWER_FULL);
    steps(w.ptr, 150);
    CHECK(rotor(w.ptr) > 25.0f);
    steps(w.ptr, 120);
    CHECK(cable(w.ptr).seated == 1); // and it stays in
    // The plug went back from where it lay on the counter: the cord is still one piece.
    CHECK(widestCordGap(w.ptr, c) < 0.005f);
}

TEST_CASE("pulling a plug while it is carried in stops it short of the socket")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kByCounter);
    const SimCable c = cable(w.ptr);
    steps(w.ptr, 10);
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 0) == 1);
    steps(w.ptr, 60);
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 1) == 1);
    sim_world_step(w.ptr);
    REQUIRE(cable(w.ptr).seating == 1);

    // A clone taken while the plug is carried carries it the same way. Jolt's own state leaves
    // out that the plug is kinematic, so this fails if the clone does not put it back.
    SimWorld* copy = sim_world_clone(w.ptr);
    REQUIRE(copy != nullptr);
    for (int i = 0; i < 60; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy);
        REQUIRE(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    }
    CHECK(cable(copy).seated == 1);
    sim_world_destroy(copy);

    // Pulled again, and seated again, then pulled while it is on the way.
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 0) == 1);
    steps(w.ptr, 60);
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 1) == 1);
    sim_world_step(w.ptr);
    REQUIRE(cable(w.ptr).seating == 1);
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 0) == 1);
    sim_world_step(w.ptr);
    CHECK(cable(w.ptr).seating == 0);
    CHECK(cable(w.ptr).seated == 0);
    steps(w.ptr, 60);
    CHECK(cable(w.ptr).seated == 0);
    CHECK(sim_world_power_supply(w.ptr, c.appliance) == 0);
}

TEST_CASE("a plug input is refused for a bad actor, plug or value, and ignored out of reach")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId near = sim_world_add_character(w.ptr, kByCounter);
    const float farAway[3] = {0.5f, 0.05f, 2.6f};
    const SimObjectId far = sim_world_add_character(w.ptr, farAway);
    const SimCable c = cable(w.ptr);

    CHECK(sim_world_input_plug(nullptr, near, c.plug, 0) == 0);
    CHECK(sim_world_input_plug(w.ptr, SIM_NO_OBJECT, c.plug, 0) == 0); // no actor
    CHECK(sim_world_input_plug(w.ptr, c.appliance, c.plug, 0) == 0);   // the actor is not a character
    CHECK(sim_world_input_plug(w.ptr, near, c.appliance, 0) == 0);     // not a plug
    CHECK(sim_world_input_plug(w.ptr, near, 99999, 0) == 0);           // no such object
    CHECK(sim_world_input_plug(w.ptr, near, c.plug, 2) == 0);
    CHECK(sim_world_input_plug(w.ptr, near, c.plug, -1) == 0);
    CHECK(sim_world_cable(w.ptr, 1, nullptr) == 0);
    SimCable none{};
    CHECK(sim_world_cable(w.ptr, -1, &none) == 0);
    CHECK(sim_world_cable(w.ptr, 1, &none) == 0);
    CHECK(sim_world_cable_count(nullptr) == 0);
    CHECK(sim_world_power_port_count(nullptr) == 0);
    CHECK(sim_world_power_supply(nullptr, c.appliance) == -1);

    REQUIRE(sim_world_input_plug(w.ptr, far, c.plug, 0) == 1);
    sim_world_step(w.ptr);
    CHECK(cable(w.ptr).seated == 1); // queued, but out of reach

    REQUIRE(sim_world_input_plug(w.ptr, near, c.plug, 1) == 1);
    sim_world_step(w.ptr);
    CHECK(cable(w.ptr).seated == 1); // already in: nothing changes
}

TEST_CASE("a fan that falls off the counter yanks its plug out when the cord pulls past break_force_n")
{
    // The fan starts hanging over the front edge of the counter, so it tips off. Its cord, laid
    // along the counter, is shorter than the drop to the floor, so the fall pulls it tight.
    Variant falls;
    replaceAll(falls.bundle, "0.44]", "0.66]");
    falls.load();
    REQUIRE(falls.world->ptr != nullptr);
    SimWorld* w = falls.world->ptr;
    const SimObjectId fan = cable(w).appliance;
    CHECK(cable(w).seated == 1);
    int pulledAt = -1;
    for (int i = 0; i < 180 && pulledAt < 0; ++i)
    {
        sim_world_step(w);
        if (cable(w).seated == 0)
            pulledAt = i;
    }
    INFO("pulled out at step ", pulledAt);
    CHECK(pulledAt > 0);
    CHECK(pulledAt < 90); // within the fall, not long after it
    CHECK(sim_world_power_supply(w, fan) == 0);
    steps(w, 300);
    CHECK(cable(w).seated == 0);

    // The same fall with a seat that holds anything: the cord stays plugged in, so the limit is
    // what let go.
    Variant holds;
    replaceAll(holds.bundle, "0.44]", "0.66]");
    replace(holds.bundle, "\"break_force_n\": 40.0", "\"break_force_n\": 100000.0");
    holds.load();
    REQUIRE(holds.world->ptr != nullptr);
    steps(holds.world->ptr, 180);
    CHECK(cable(holds.world->ptr).seated == 1);
    // It did fall: it hangs on its cord below the counter top (0.9 m).
    for (int32_t k = 0; k < sim_world_object_count(holds.world->ptr); ++k)
    {
        SimObjectInfo info{};
        REQUIRE(sim_world_object_info(holds.world->ptr, k, &info) == 1);
        if (info.id != fan)
            continue;
        float pos[3]{}, rot[4]{};
        REQUIRE(sim_world_object_pose(holds.world->ptr, k, pos, rot) == 1);
        CHECK(pos[1] < 0.9f);
    }
    CHECK(sim_world_power_supply(holds.world->ptr, fan) == SIM_POWER_FULL);
}

TEST_CASE("a socket short of power feeds the higher priority load first and the rest gets what is left")
{
    Variant two;
    // A second, low priority fan at the other end of the counter on the same socket, which now
    // supplies 60 W: the first fan's 45 W is served, the second gets the last 15 W of its 45.
    two.bundle.add(SIM_CONTENT_PROP, R"({"id": "fan_base_low", "extends": "fan_base", "aspects": {
        "power": { "ports": [{ "id": "motor", "role": "load", "watts": 45, "priority": "low" }] }}})");
    two.bundle.add(SIM_CONTENT_PROP, R"({"id": "weak_socket", "extends": "wall_socket", "aspects": {
        "power": { "ports": [{ "id": "outlet", "role": "source", "watts": 60 }] }}})");
    replace(two.bundle, "{ \"prop\": \"wall_socket\", \"at\": [3.6, 1.15, 0.006] }",
            "{ \"prop\": \"weak_socket\", \"at\": [3.6, 1.15, 0.006] }, { \"prop\": \"fan_base_low\", \"at\": [2.75, 0.97, 0.44] }");
    // Two plugs side by side in the one outlet.
    replace(two.bundle, "\"at\": [0.0, 0.0, 0.008]", "\"at\": [-0.02, 0.0, 0.008]");
    replace(two.bundle, "[[3.66, 0.912, 0.26], [3.6, 0.912, 0.1], [3.6, 1.15, 0.09]]",
            "[[3.66, 0.912, 0.26], [3.58, 0.912, 0.1], [3.58, 1.15, 0.09]]");
    replace(two.bundle, "\"cables\": [", R"("cables": [
    {
      "appliance": { "place": 17, "at": [0.0, -0.05, -0.075], "port": "motor" },
      "socket": { "place": 16, "at": [0.02, 0.0, 0.008], "port": "outlet" },
      "via": [[2.75, 0.912, 0.2], [2.75, 0.912, 0.05], [3.62, 0.912, 0.05], [3.62, 1.15, 0.09]],
      "links": 32, "link_half_width": 0.004, "link_mass": 0.006, "link_material": "pvc", "plug": "plug",
      "damping": 0.3, "break_force_n": 40.0, "reach_m": 1.6, "seat_m": 0.4, "seat_speed_m_s": 0.6
    },)");
    two.load();
    REQUIRE(two.world->ptr != nullptr);
    SimWorld* w = two.world->ptr;
    REQUIRE(sim_world_cable_count(w) == 2);
    const SimObjectId low = cable(w, 0).appliance;
    const SimObjectId normal = cable(w, 1).appliance;
    CHECK(std::string(sim_world_object_prop(w, sim_world_object_count(w) - 1)) == "plug");
    CHECK(sim_world_power_supply(w, normal) == SIM_POWER_FULL);
    CHECK(sim_world_power_supply(w, low) == 15 * SIM_POWER_FULL / 45);
    steps(w, 60);
    CHECK(cable(w, 0).seated == 1);
    CHECK(cable(w, 1).seated == 1);
    CHECK(sim_world_power_supply(w, low) == 15 * SIM_POWER_FULL / 45);

    // Pull the first fan's plug and the low priority fan gets everything it asks.
    const SimObjectId cook = sim_world_add_character(w, kByCounter);
    REQUIRE(sim_world_input_plug(w, cook, cable(w, 1).plug, 0) == 1);
    sim_world_step(w);
    CHECK(sim_world_power_supply(w, normal) == 0);
    CHECK(sim_world_power_supply(w, low) == SIM_POWER_FULL);
}

TEST_CASE("plug, power and motor are state: a clone mid spin-down with a queued plug input stays in step")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const SimObjectId cook = sim_world_add_character(w.ptr, kByCounter);
    const SimCable c = cable(w.ptr);
    steps(w.ptr, 5);
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 0) == 1);
    steps(w.ptr, 100); // pulled, and halfway run down
    REQUIRE(sim_world_input_plug(w.ptr, cook, c.plug, 1) == 1);
    SimWorld* copy = sim_world_clone(w.ptr);
    REQUIRE(copy != nullptr);
    CHECK(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    for (int i = 0; i < 200; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy);
        REQUIRE(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    }
    CHECK(cable(copy).seated == 1);
    CHECK(rotor(copy) == rotor(w.ptr));

    // A world that did not pull the plug differs.
    World other(simtest::roomDesc());
    sim_world_add_character(other.ptr, kByCounter);
    steps(other.ptr, 305);
    CHECK(sim_world_state_hash(other.ptr) != sim_world_state_hash(w.ptr));
    sim_world_destroy(copy);
}

TEST_CASE("every cable field reaches the scene hash, so peers with different cords never agree")
{
    const std::uint64_t shipped = sim_scene_hash(simtest::shippedRoom());
    const char* const changes[][2] = {
        {"\"break_force_n\": 40.0", "\"break_force_n\": 41.0"},
        {"\"seat_m\": 0.4", "\"seat_m\": 0.3"},
        {"\"seat_speed_m_s\": 0.6", "\"seat_speed_m_s\": 0.7"},
        {"\"reach_m\": 1.6", "\"reach_m\": 1.5"},
        {"\"links\": 16", "\"links\": 15"},
        {"\"damping\": 0.3", "\"damping\": 0.31"},
        {"\"link_mass\": 0.006", "\"link_mass\": 0.007"},
        {"\"damping\": 0.3", "\"damping\": 0.3"}, // unchanged: the control
        {"[3.6, 0.912, 0.1]", "[3.6, 0.912, 0.12]"},
        {"\"at\": [0.0, 0.0, 0.008]", "\"at\": [0.0, 0.001, 0.008]"},
    };
    for (const auto& change : changes)
    {
        INFO("changing ", change[0]);
        Bundle bundle = simtest::shippedContent();
        bool found = false;
        for (auto& text : bundle.texts)
        {
            const auto at = text.find(change[0]);
            if (at != std::string::npos)
            {
                text.replace(at, std::strlen(change[0]), change[1]);
                found = true;
                break;
            }
        }
        REQUIRE(found);
        simtest::Scene scene(bundle, "room");
        REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
        if (std::strcmp(change[0], change[1]) == 0)
            CHECK(sim_scene_hash(scene.ptr) == shipped);
        else
            CHECK(sim_scene_hash(scene.ptr) != shipped);
    }
}

TEST_CASE("bad power data is refused")
{
    const struct
    {
        const char* what;
        std::string from, to;
        const char* field; // empty: the scene loads and world creation is refused
    } bad[] = {
        {"a role", "\"role\": \"load\", \"watts\": 45", "\"role\": \"drain\", \"watts\": 45", "role"},
        {"no watts", "\"watts\": 45", "\"watts\": 0", "watts"},
        {"fractional watts", "\"watts\": 45", "\"watts\": 45.5", "watts"},
        {"a priority", "\"priority\": \"normal\"", "\"priority\": \"urgent\"", "priority"},
        {"a priority on a source", "\"watts\": 3000 }", "\"watts\": 3000, \"priority\": \"low\" }", "priority"},
        {"an unknown key", "\"watts\": 3000 }", "\"watts\": 3000, \"volts\": 230 }", "volts"},
        {"no ports", "\"ports\": [{ \"id\": \"outlet\", \"role\": \"source\", \"watts\": 3000 }]", "\"ports\": []", "ports"},
        {"a cable place", "\"place\": 16", "\"place\": 99", "place"},
        {"a cable end far outside its prop", "\"at\": [0.0, -0.05, -0.075]", "\"at\": [0.0, -0.05, -0.5]", "at"},
        {"a socket that moves", "\"place\": 16", "\"place\": 3", "socket"},
        {"a socket with no power", "\"place\": 16", "\"place\": 0", "socket"},
        {"a motor powered by a prop with no power", "\"powered_by\": \"fan_base\"", "\"powered_by\": \"fan_head\"", "powered_by"},
        {"a motor powered by nothing", "\"powered_by\": \"fan_base\"", "\"powered_by\": \"nothing\"", "powered_by"},
        {"a plug that names nothing", "\"plug\": \"plug\"", "\"plug\": \"nothing\"", "plug"},
        {"break force", "\"break_force_n\": 40.0", "\"break_force_n\": 0", "break_force_n"},
        {"links", "\"links\": 16", "\"links\": 65", "links"},
        {"no seat speed", "\"seat_speed_m_s\": 0.6", "\"seat_speed_m_s\": 0", "seat_speed_m_s"},
        {"a seat speed too fast", "\"seat_speed_m_s\": 0.6", "\"seat_speed_m_s\": 11", "seat_speed_m_s"},
        {"a load port the fan does not have", "\"port\": \"motor\"", "\"port\": \"blades\"", ""},
        {"a socket port the socket does not have", "\"port\": \"outlet\" }", "\"port\": \"motor\" }", ""},
    };
    for (const auto& v : bad)
    {
        INFO("changing ", v.what);
        Variant variant;
        replace(variant.bundle, v.from, v.to);
        simtest::Scene scene(variant.bundle, "room");
        if (*v.field)
        {
            CHECK(scene.ptr == nullptr);
            CHECK_MESSAGE(scene.error.find(v.field) != std::string::npos, scene.error);
        }
        else
        {
            REQUIRE_MESSAGE(scene.ptr != nullptr, scene.error);
            World world(sim_scene_world_desc(scene.ptr));
            CHECK(world.ptr == nullptr);
        }
    }
}
