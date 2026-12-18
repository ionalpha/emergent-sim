// Tests of the world as a whole: things no single system can show on its own.

#include "sim/moisture.h"
#include "sim/rigid_bodies.h"
#include "sim/characters.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

using simtest::World;

namespace
{
// Drives a world through a fixed script: a player walks a loop, jumps, and shakes the room.
void scriptedStep(World& w, SimObjectId player, int step)
{
    if (step == 0)
        return;
    const int leg = (step / 60) % 4;
    const float dirs[4][2] = {{1, 0}, {0, -1}, {-1, 0}, {0, 1}};
    SimCharacterInput in{dirs[leg][0], dirs[leg][1], 0.25f * static_cast<float>(leg), 0};
    if (step % 97 == 0)
        in.flags |= SIM_MOVE_JUMP;
    if (step % 150 < 40)
        in.flags |= SIM_MOVE_SPRINT;
    REQUIRE(sim_world_input_character(w.ptr, player, &in) == 1);
    if (step == 120 || step == 250)
        REQUIRE(sim_world_input_shake(w.ptr, player, 3.0f) == 1);
}
} // namespace

TEST_CASE("same inputs give the same state at every step")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World a(desc);
    World b(desc);
    REQUIRE(a.ptr != nullptr);
    REQUIRE(b.ptr != nullptr);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    const SimObjectId pa = sim_world_add_character(a.ptr, spawn);
    const SimObjectId pb = sim_world_add_character(b.ptr, spawn);
    REQUIRE(pa == pb);
    for (int i = 0; i < 400; ++i)
    {
        scriptedStep(a, pa, i);
        scriptedStep(b, pb, i);
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
        INFO("step ", i);
        REQUIRE(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    }
}

TEST_CASE("different inputs give different states")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World a(desc);
    World b(desc);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    const SimObjectId pa = sim_world_add_character(a.ptr, spawn);
    sim_world_add_character(b.ptr, spawn);
    for (int i = 0; i < 30; ++i)
    {
        const SimCharacterInput in{1.0f, 0.0f, 0.0f, 0};
        sim_world_input_character(a.ptr, pa, &in);
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
    }
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
}

TEST_CASE("object ids are unique, start at 1, and resolve to their index")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    sim_world_add_character(w.ptr, spawn);
    std::set<SimObjectId> ids;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        SimObjectInfo info{};
        REQUIRE(sim_world_object_info(w.ptr, i, &info) == 1);
        CHECK(info.id >= 1);
        CHECK(sim_world_object_index(w.ptr, info.id) == i);
        ids.insert(info.id);
    }
    CHECK(ids.size() == static_cast<size_t>(sim_world_object_count(w.ptr)));
    CHECK(sim_world_object_index(w.ptr, SIM_NO_OBJECT) == -1);
}

TEST_CASE("object reads refuse bad arguments and write nothing")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const int32_t n = sim_world_object_count(w.ptr);
    SimObjectInfo info{};
    float pos[3] = {7, 7, 7};
    float rot[4] = {7, 7, 7, 7};
    CHECK(sim_world_object_info(w.ptr, -1, &info) == 0);
    CHECK(sim_world_object_info(w.ptr, n, &info) == 0);
    CHECK(sim_world_object_info(w.ptr, 0, nullptr) == 0);
    CHECK(sim_world_object_pose(w.ptr, n, pos, rot) == 0);
    CHECK(pos[0] == 7.0f);
    CHECK(sim_world_object_count(nullptr) == 0);
    CHECK(sim_world_object_index(nullptr, 1) == -1);
    SimRayHit hit{};
    const float o[3] = {0, 0, 0};
    CHECK(sim_world_raycast(nullptr, o, o, SIM_NO_OBJECT, &hit) == 0);
}

TEST_CASE("invalid room descriptions are rejected")
{
    SimWorldDesc d = simtest::roomDesc();
    d.cells_x = 0;
    CHECK(World(d).ptr == nullptr);
    d = simtest::roomDesc();
    d.cells_y = 513;
    CHECK(World(d).ptr == nullptr);
    d = simtest::roomDesc();
    d.cell_size = 0.0f;
    CHECK(World(d).ptr == nullptr);
    CHECK(sim_world_create(nullptr) == nullptr);
}

// Hosts blend between the previous and current pose to draw smoothly above 60 Hz. The previous
// pose must be exactly the pose the step started from, for every object.
TEST_CASE("previous pose is the pose before the last step")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    REQUIRE(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 5.0f) == 1);
    const int count = sim_world_object_count(w.ptr);
    REQUIRE(count > 0);

    struct Pose
    {
        float p[3];
        float r[4];
    };
    for (int step = 0; step < 30; ++step)
    {
        std::vector<Pose> before(static_cast<std::size_t>(count));
        for (int i = 0; i < count; ++i)
            REQUIRE(sim_world_object_pose(w.ptr, i, before[i].p, before[i].r) == 1);
        sim_world_step(w.ptr);
        for (int i = 0; i < count; ++i)
        {
            Pose prev{};
            REQUIRE(sim_world_object_previous_pose(w.ptr, i, prev.p, prev.r) == 1);
            for (int k = 0; k < 3; ++k)
                CHECK(prev.p[k] == before[i].p[k]);
            for (int k = 0; k < 4; ++k)
                CHECK(prev.r[k] == before[i].r[k]);
        }
    }

    float p[3], r[4];
    CHECK(sim_world_object_previous_pose(w.ptr, count, p, r) == 0);
    CHECK(sim_world_object_previous_pose(nullptr, 0, p, r) == 0);
}

// ---- Scenes ----------------------------------------------------------------------------------

namespace
{
std::string roomSceneBytes()
{
    // The test file sits at tests/world/, so the content folder is two levels up.
    std::string path = __FILE__;
    for (int up = 0; up < 3; ++up)
        path = path.substr(0, path.find_last_of("/\\"));
    std::ifstream in(path + "/content/scenes/water_room/bundle.json", std::ios::binary);
    std::stringstream text;
    text << in.rdbuf();
    return text.str();
}

struct SceneWorld
{
    explicit SceneWorld(const std::string& bytes) : ptr(sim_world_create_scene(bytes.data(), bytes.size())) {}
    ~SceneWorld() { sim_world_destroy(ptr); }
    SceneWorld(const SceneWorld&) = delete;
    SceneWorld& operator=(const SceneWorld&) = delete;
    SimWorld* ptr;
};

const char* kTiny =
    R"({"id":"tiny","version":1,"grid":{"cells":[4,4,4],"cell_size_m":0.5},)"
    R"("materials":[{"id":"stone"}],)"
    R"("props":[{"id":"floor","kind":"room","material":"stone","half":[2,0.1,2],"at":[1,-0.1,1],"static":true}]})";

std::string tinyWith(const std::string& from, const std::string& to)
{
    std::string s = kTiny;
    const std::size_t at = s.find(from);
    REQUIRE(at != std::string::npos);
    return s.replace(at, from.size(), to);
}

std::string scenePropCount(int props, int maxBodies)
{
    std::string s = R"({"id":"many","version":1,"grid":{"cells":[4,4,4],"cell_size_m":0.5},)";
    s += R"("limits":{"max_bodies":)" + std::to_string(maxBodies) + R"(},"materials":[{"id":"stone"}],"props":[)";
    for (int i = 0; i < props; ++i)
    {
        if (i)
            s += ",";
        s += R"({"id":"p)" + std::to_string(i) + R"(","kind":"room","material":"stone","half":[0.1,0.1,0.1],"at":[)" +
             std::to_string(0.5 * i) + R"(,0.2,1],"static":true})";
    }
    return s + "]}";
}

std::string invalidReason(const std::string& bytes)
{
    char error[256] = {};
    REQUIRE(sim_scene_validate(bytes.data(), bytes.size(), error, sizeof error) == 0);
    return error;
}
} // namespace

TEST_CASE("the water room bundle builds a world with the room, the radiator and the towel")
{
    const std::string bytes = roomSceneBytes();
    REQUIRE(!bytes.empty());
    SceneWorld scene(bytes);
    REQUIRE(scene.ptr != nullptr);
    REQUIRE(sim_world_ok(scene.ptr) == 1);
    bool room = false, radiator = false, towel = false;
    int props = 0;
    for (int32_t i = 0; i < sim_world_object_count(scene.ptr); ++i)
    {
        SimObjectInfo info{};
        REQUIRE(sim_world_object_info(scene.ptr, i, &info) == 1);
        float p[3], r[4];
        REQUIRE(sim_world_object_pose(scene.ptr, i, p, r) == 1);
        room = room || info.kind == SIM_OBJECT_ROOM;
        props += info.kind == SIM_OBJECT_PROP ? 1 : 0;
        const std::string prop = sim_world_object_prop(scene.ptr, i) ? sim_world_object_prop(scene.ptr, i) : "";
        radiator = radiator || prop == "radiator";
        towel = towel || prop == "towel";
    }
    CHECK(room);
    CHECK(props > 0);
    CHECK(radiator);
    CHECK(towel);
    CHECK(sim_world_measure(scene.ptr, "glass_mg") > 0); // the pane holds the water the wipe takes
}

TEST_CASE("a scene world is deterministic and its hash depends on the scene, not on how it is written")
{
    const std::string bytes = roomSceneBytes();
    SceneWorld a(bytes);
    SceneWorld b(bytes);
    REQUIRE(a.ptr != nullptr);
    REQUIRE(b.ptr != nullptr);
    for (int i = 0; i < 120; ++i)
    {
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
        REQUIRE(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    }
    CHECK(sim_world_ok(a.ptr) == 1);
    CHECK(std::string(sim_world_fault(a.ptr)).empty());

    // The same scene with its keys in another order and extra whitespace is the same world.
    const std::string reordered =
        "{\n \"props\": [ {\"static\": true, \"at\": [1, -0.1, 1], \"half\": [2, 0.1, 2], \"material\": \"stone\","
        " \"kind\": \"room\", \"id\": \"floor\"} ],\n \"materials\": [ {\"id\": \"stone\"} ],\n"
        " \"grid\": {\"cell_size_m\": 0.5, \"cells\": [4, 4, 4]}, \"version\": 1, \"id\": \"tiny\" }\n";
    SceneWorld t1(kTiny);
    SceneWorld t2(reordered);
    REQUIRE(t1.ptr != nullptr);
    REQUIRE(t2.ptr != nullptr);
    CHECK(sim_world_state_hash(t1.ptr) == sim_world_state_hash(t2.ptr));

    // A different value is a different world from the first hash.
    SceneWorld t3(tinyWith("0.1", "0.2"));
    REQUIRE(t3.ptr != nullptr);
    CHECK(sim_world_state_hash(t1.ptr) != sim_world_state_hash(t3.ptr));
}

TEST_CASE("malformed or out of range scenes are refused with the field path")
{
    CHECK(sim_world_create_scene(nullptr, 10) == nullptr);
    CHECK(sim_world_create_scene(kTiny, 0) == nullptr);
    CHECK(invalidReason(tinyWith("\"stone\"}],", "\"stone\"},{\"id\":\"stone\"}],")).rfind("materials[1].id", 0) == 0);
    CHECK(invalidReason(tinyWith("\"material\":\"stone\"", "\"material\":\"wool\"")).rfind("props[0].material", 0) == 0);
    CHECK(invalidReason(tinyWith("\"static\":true", "\"static\":1")).rfind("props[0].static", 0) == 0);
    CHECK(invalidReason(tinyWith("[4,4,4]", "[4,4,513]")).rfind("grid.cells[2]", 0) == 0);
    CHECK(invalidReason(tinyWith("0.5}", "0}")).rfind("grid", 0) == 0);
    CHECK(invalidReason(tinyWith("\"version\":1", "\"version\":2")).rfind("scene.version", 0) == 0);
    CHECK(invalidReason(tinyWith("\"floor\"", "\"Floor\"")).rfind("props[0].id", 0) == 0);
    CHECK(invalidReason(tinyWith("[2,0.1,2]", "[2,0.1,1e999]")).rfind("json", 0) == 0);
    CHECK(invalidReason(tinyWith("\"kind\"", "\"colour\"")).rfind("props[0].colour", 0) == 0);
    CHECK(invalidReason(tinyWith("\"id\":\"tiny\"", "\"id\":\"tiny\",\"id\":\"again\"")).rfind("json", 0) == 0);
    CHECK(invalidReason(std::string(kTiny) + " x").rfind("json", 0) == 0);
    std::string deep(40, '[');
    CHECK(invalidReason(deep).rfind("json", 0) == 0);
    CHECK(invalidReason(std::string(SIM_SCENE_MAX_BYTES + 1, ' ')).rfind("scene", 0) == 0);
    CHECK(invalidReason(tinyWith("\"props\":[", "\"heat\":{\"ambient_c\":2000},\"props\":[")).rfind("heat.ambient_c", 0) == 0);
    CHECK(invalidReason(tinyWith("\"static\":true", "\"static\":true,\"initial_c\":1001")).rfind("props[0].initial_c", 0) == 0);
    CHECK(sim_scene_validate(kTiny, std::string(kTiny).size(), nullptr, 0) == 1);
    char small[8] = {};
    CHECK(sim_scene_validate("{", 1, small, sizeof small) == 0);
    CHECK(std::string(small).size() == 7);
}

TEST_CASE("props and materials are bounded")
{
    const std::string ok = scenePropCount(8, 8);
    SceneWorld w(ok);
    REQUIRE(w.ptr != nullptr);
    CHECK(sim_world_object_count(w.ptr) == 8);
    // More props than the scene's own body limit never gets a world.
    const std::string over = scenePropCount(9, 8);
    CHECK(sim_world_create_scene(over.data(), over.size()) == nullptr);
    std::string many = scenePropCount(513, 4096);
    CHECK(invalidReason(many).rfind("scene.props", 0) == 0);
}

TEST_CASE("running out of physics bodies faults the world instead of drawing a broken frame")
{
    // Two props fill two of the three bodies. The first character takes the last one. The second has
    // no body to mirror it, which Jolt reports by returning an invalid id.
    const std::string bytes = scenePropCount(2, 3);
    SceneWorld w(bytes);
    REQUIRE(w.ptr != nullptr);
    const float a[3] = {1.0f, 0.05f, 1.0f};
    const float b[3] = {1.5f, 0.05f, 1.0f};
    const SimObjectId first = sim_world_add_character(w.ptr, a);
    REQUIRE(first != SIM_NO_OBJECT);
    sim_world_step(w.ptr);
    CHECK(sim_world_ok(w.ptr) == 1);
    const uint64_t steps = sim_world_step_count(w.ptr);
    REQUIRE(sim_world_add_character(w.ptr, b) != SIM_NO_OBJECT);
    sim_world_step(w.ptr);
    CHECK(sim_world_ok(w.ptr) == 0);
    CHECK(std::string(sim_world_fault(w.ptr)).find("rigid_bodies") == 0);
    CHECK(sim_world_step_count(w.ptr) == steps);
    // Valid commands must not change the failed frame a host is inspecting.
    SimCharacterInput move{};
    move.move_x = 1.0f;
    const SimSpillInput spill{1000, 0, 1, 1000, 100, 10, 0, 500, 10, 100};
    const int32_t count = sim_world_object_count(w.ptr);
    const std::string fault = sim_world_fault(w.ptr);
    const uint64_t hash = sim_world_state_hash(w.ptr);
    sim_world_step(w.ptr);
    CHECK(sim_world_state_hash(w.ptr) == hash);
    CHECK(sim_world_wipe(w.ptr, first) == 0);
    CHECK(sim_world_input_character(w.ptr, first, &move) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 1.0f) == 0);
    CHECK(sim_world_spill(w.ptr, SIM_NO_OBJECT, &spill) == 0);
    CHECK(sim_world_add_character(w.ptr, a) == SIM_NO_OBJECT);
    CHECK(sim_world_object_count(w.ptr) == count);
    CHECK(sim_world_step_count(w.ptr) == steps);
    CHECK(sim_world_fault(w.ptr) == fault);
    CHECK(sim_world_state_hash(w.ptr) == hash);
    CHECK(sim_world_ok(nullptr) == 0);
    CHECK(std::string(sim_world_fault(nullptr)).empty());
}

TEST_CASE("a wipe is queued only for a character, hashed, and cleared by the step")
{
    SceneWorld a(roomSceneBytes());
    SceneWorld b(roomSceneBytes());
    REQUIRE(a.ptr != nullptr);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    const SimObjectId pa = sim_world_add_character(a.ptr, spawn);
    const SimObjectId pb = sim_world_add_character(b.ptr, spawn);
    REQUIRE(pa == pb);
    CHECK(sim_world_wipe(a.ptr, SIM_NO_OBJECT) == 0);
    CHECK(sim_world_wipe(a.ptr, 1) == 0); // object 1 is a wall
    CHECK(sim_world_wipe(a.ptr, 9999) == 0);
    CHECK(sim_world_wipe(nullptr, pa) == 0);
    CHECK(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    REQUIRE(sim_world_wipe(a.ptr, pa) == 1);
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
    sim_world_step(a.ptr);
    sim_world_step(b.ptr);
    CHECK(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
}

TEST_CASE("clones of scene worlds step in lockstep with the source")
{
    SceneWorld w(roomSceneBytes());
    REQUIRE(w.ptr != nullptr);
    const float spawn[3] = {1.0f, 0.05f, 2.4f};
    sim_world_add_character(w.ptr, spawn);
    for (int i = 0; i < 40; ++i)
        sim_world_step(w.ptr);
    SimWorld* copy = sim_world_clone(w.ptr);
    REQUIRE(copy != nullptr);
    CHECK(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    for (int i = 0; i < 40; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy);
        REQUIRE(sim_world_state_hash(copy) == sim_world_state_hash(w.ptr));
    }
    sim_world_destroy(copy);
}

TEST_CASE("measuring an unknown key or a null world says so and changes nothing")
{
    SceneWorld w(roomSceneBytes());
    REQUIRE(w.ptr != nullptr);
    const uint64_t hash = sim_world_state_hash(w.ptr);
    CHECK(sim_world_measure(w.ptr, "no_such_key") == INT64_MIN);
    CHECK(sim_world_measure(w.ptr, nullptr) == INT64_MIN);
    CHECK(sim_world_measure(nullptr, "towel_mg") == INT64_MIN);
    CHECK(sim_world_state_hash(w.ptr) == hash);
}
