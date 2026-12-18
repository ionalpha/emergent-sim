#include "sim/characters.h"
#include "sim/air.h"
#include <algorithm>
#include "sim/rigid_bodies.h"
#include "sim/sim.h"

#include "support/content.hpp"
#include "support/world.hpp"

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <memory>
#include <string>
#include <vector>

using simtest::World;

namespace
{
SimObjectInfo infoAt(const World& w, int32_t i)
{
    SimObjectInfo info{};
    REQUIRE(sim_world_object_info(w.ptr, i, &info) == 1);
    return info;
}
} // namespace

TEST_CASE("a curtain behind the five slats yields to a hand and restores mid pull")
{
    simtest::Scene scene(simtest::shippedContent(), "net");
    INFO(scene.error);
    REQUIRE(scene.ptr != nullptr);
    World w(sim_scene_world_desc(scene.ptr));
    REQUIRE(w.ptr != nullptr);
    int slats = 0;
    for (int i = 0; i < sim_world_object_count(w.ptr); ++i)
        if (std::string(sim_world_object_prop(w.ptr, i)) == "blind_slat")
            ++slats;
    CHECK(slats == 5);
    const float feet[] = {2.7f, 0.05f, 1.66f};
    const auto actor = sim_world_add_character(w.ptr, feet);
    REQUIRE(actor != SIM_NO_OBJECT);
    for (int i = 0; i < 180; ++i)
        sim_world_step(w.ptr);
    const float eye[] = {2.7f, 1.6f, 1.66f};
    const float ray[] = {1.5f, 0.3f, 0};
    SimRayHit hit{};
    REQUIRE(sim_world_raycast(w.ptr, eye, ray, actor, &hit) == 1);
    CHECK(hit.position[0] > 3.86f);
    CHECK(hit.position[0] < 3.99f);
    const float aim[] = {0.9805807f, 0.1961161f, 0};
    for (int i = 0; i < 18; ++i)
    {
        REQUIRE(sim_world_input_grip(w.ptr, actor, aim, i ? SIM_GRIP_HOLD : SIM_GRIP_BEGIN) == 1);
        sim_world_step(w.ptr);
    }
    SimRayHit pulled{};
    REQUIRE(sim_world_raycast(w.ptr, eye, ray, actor, &pulled) == 1);
    CHECK(pulled.position[0] < hit.position[0] - 0.025f);
    REQUIRE(sim_world_input_grip(w.ptr, actor, aim, SIM_GRIP_HOLD) == 1);
    std::unique_ptr<SimWorld, decltype(&sim_world_destroy)> copy(sim_world_clone(w.ptr), sim_world_destroy);
    REQUIRE(copy != nullptr);
    for (int i = 0; i < 120; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy.get());
        REQUIRE(sim_world_ok(w.ptr));
        REQUIRE(sim_world_state_hash(w.ptr) == sim_world_state_hash(copy.get()));
    }
}

namespace
{
void changeNet(simtest::Bundle& bundle, const std::string& before, const std::string& after)
{
    for (auto& text : bundle.texts)
        if (text.find("\"id\": \"net\"") != std::string::npos)
        {
            const auto at = text.find(before);
            REQUIRE(at != std::string::npos);
            text.replace(at, before.size(), after);
            return;
        }
    FAIL("missing net scene");
}
} // namespace

TEST_CASE("curtain rejects invalid geometry and hashes physical settings")
{
    auto bundle = simtest::shippedContent();
    changeNet(bundle, "\"drop\": 0.4", "\"drop\": 3");
    simtest::Scene invalid(bundle, "net");
    CHECK(invalid.ptr == nullptr);
    CHECK(invalid.error.find("drop") != std::string::npos);
    changeNet(bundle, "\"drop\": 3", "\"drop\": 0.4");
    changeNet(bundle, "\"drag\": 6", "\"drag\": 0");
    simtest::Scene original(simtest::shippedContent(), "net"), still(bundle, "net");
    REQUIRE(original.ptr);
    REQUIRE(still.ptr);
    World a(sim_scene_world_desc(original.ptr)), b(sim_scene_world_desc(still.ptr));
    REQUIRE(a.ptr);
    REQUIRE(b.ptr);
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
    SimCurtain panel{};
    CHECK(sim_world_curtain(a.ptr, -1, &panel) == 0);
    CHECK(sim_world_curtain(a.ptr, 1, &panel) == 0);
    CHECK(sim_world_curtain(a.ptr, 0, nullptr) == 0);
}

TEST_CASE("a curtain hem in the fan jet moves away from a still control")
{
    auto input = simtest::shippedContent();
    changeNet(input, "3.932, 2.145, 1.5", "3.22, 1.49, 0.44");
    changeNet(input, "\"width\": 1.4", "\"width\": 0.48");
    simtest::Scene windy(input, "net");
    changeNet(input, "\"drag\": 6", "\"drag\": 0");
    simtest::Scene still(input, "net");
    REQUIRE(windy.ptr);
    REQUIRE(still.ptr);
    World a(sim_scene_world_desc(windy.ptr)), b(sim_scene_world_desc(still.ptr));
    REQUIRE(a.ptr);
    REQUIRE(b.ptr);
    float peak = 0, displacement = 0;
    for (int tick = 0; tick < 300; ++tick)
    {
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
        SimCurtain moving{}, control{};
        REQUIRE(sim_world_curtain(a.ptr, 0, &moving));
        REQUIRE(sim_world_curtain(b.ptr, 0, &control));
        for (int j = 85; j < 102; ++j)
        {
            float wind[3]{};
            REQUIRE(sim_air_sample(a.ptr, moving.points[j], wind));
            peak = std::max(peak, -wind[0]);
            displacement = std::max(displacement, control.points[j][0] - moving.points[j][0]);
        }
    }
    CHECK(peak > 0.1f);
    CHECK(displacement > 0.002f);
}

TEST_CASE("a thrown crate deflects a curtain by contact with air drag disabled")
{
    auto input = simtest::shippedContent();
    changeNet(input, "3.932, 2.145, 1.5", "3.42, 2.145, 2.2");
    changeNet(input, "\"drag\": 6", "\"drag\": 0");
    changeNet(input, "1.6, 0.4, 1.4", "2.69, 1.83, 2.25");
    simtest::Scene scene(input, "net");
    REQUIRE(scene.ptr);
    World w(sim_scene_world_desc(scene.ptr));
    REQUIRE(w.ptr);
    const float feet[] = {1.88f, 0.05f, 2.25f};
    const auto actor = sim_world_add_character(w.ptr, feet);
    const float aim[] = {0.9701425f, 0.2425356f, 0};
    const float eye[] = {feet[0], feet[1] + SIM_CHARACTER_EYE_HEIGHT, feet[2]};
    SimRayHit hit{};
    REQUIRE(sim_world_raycast(w.ptr, eye, aim, actor, &hit));
    REQUIRE(hit.position[0] > 2.5f);
    SimCurtain start{};
    REQUIRE(sim_world_curtain(w.ptr, 0, &start));
    float excursion = 0;
    for (int tick = 0; tick < 60; ++tick)
    {
        if (tick < 2)
            REQUIRE(sim_world_input_grip(w.ptr, actor, aim, tick == 0 ? SIM_GRIP_BEGIN : SIM_GRIP_THROW));
        sim_world_step(w.ptr);
        REQUIRE(sim_world_ok(w.ptr));
        SimCurtain panel{};
        REQUIRE(sim_world_curtain(w.ptr, 0, &panel));
        for (int i = 0; i < 17; ++i)
            CHECK(panel.points[i][1] == start.points[i][1]);
        for (int i = 17; i < 102; ++i)
        {
            excursion = std::max(excursion, panel.points[i][0] - start.points[i][0]);
            CHECK(panel.points[i][0] < 4.0f);
            float length2 = 0;
            for (int k = 0; k < 3; ++k)
            {
                const float d = panel.points[i][k] - panel.points[i - 17][k];
                length2 += d * d;
            }
            CHECK(length2 < 0.12f * 0.12f);
        }
    }
    CHECK(excursion > 0.025f);
}

TEST_CASE("loose bodies settle inside the room")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    for (int i = 0; i < 600; ++i)
        sim_world_step(w.ptr);
    const float width = desc.cells_x * desc.cell_size;
    const float height = desc.cells_y * desc.cell_size;
    const float depth = desc.cells_z * desc.cell_size;

    int dynamicBodies = 0;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        const SimObjectInfo info = infoAt(w, i);
        if (info.is_static)
            continue;
        ++dynamicBodies;
        float pos[3];
        float rot[4];
        REQUIRE(sim_world_object_pose(w.ptr, i, pos, rot) == 1);
        INFO("object ", info.id, " kind ", info.kind, " at ", pos[0], ", ", pos[1], ", ", pos[2]);
        CHECK(pos[0] > 0.0f);
        CHECK(pos[0] < width);
        CHECK(pos[1] > 0.0f);
        CHECK(pos[1] < height);
        CHECK(pos[2] > 0.0f);
        CHECK(pos[2] < depth);
    }
    // Towel, photograph, six crates, pan, the fan's base, head and rotor, three chain links and the
    // lamp; the blind's five slats and their ten cord links; the fan's sixteen cord links and its plug.
    CHECK(dynamicBodies == 48);
}

TEST_CASE("the radiator sits on the heat source cell")
{
    const SimWorldDesc desc = simtest::roomDesc();
    World w(desc);
    REQUIRE(w.ptr != nullptr);
    int radiators = 0;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        if (std::string(sim_world_object_prop(w.ptr, i)) != "radiator")
            continue;
        ++radiators;
        float pos[3];
        float rot[4];
        REQUIRE(sim_world_object_pose(w.ptr, i, pos, rot) == 1);
        CHECK(int(pos[0] / desc.cell_size) == desc.source_x);
        CHECK(int(pos[1] / desc.cell_size) == desc.source_y);
        CHECK(int(pos[2] / desc.cell_size) == desc.source_z);
    }
    CHECK(radiators == 1);
}

TEST_CASE("a ray down from the ceiling hits the floor")
{
    World w(simtest::roomDesc());
    const float origin[3] = {0.5f, 2.3f, 2.5f};
    const float down[3] = {0.0f, -3.0f, 0.0f};
    SimRayHit hit{};
    REQUIRE(sim_world_raycast(w.ptr, origin, down, SIM_NO_OBJECT, &hit) == 1);
    CHECK(hit.position[1] == doctest::Approx(0.0f).epsilon(0.001));
    CHECK(hit.normal[1] == doctest::Approx(1.0f).epsilon(0.001));
    const int32_t floor = sim_world_object_index(w.ptr, hit.object);
    REQUIRE(floor >= 0);
    CHECK(infoAt(w, floor).kind == SIM_OBJECT_ROOM);

    // Ignoring the floor, the same ray passes out of the room.
    CHECK(sim_world_raycast(w.ptr, origin, down, hit.object, &hit) == 0);
}

TEST_CASE("grip rejects invalid commands and restores a charged throw with pending input")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const float feet[] = {3.15f, 0.05f, 1.6f};
    const SimObjectId actor = sim_world_add_character(w.ptr, feet);
    REQUIRE(actor != SIM_NO_OBJECT);
    for (int i = 0; i < 30; ++i)
        sim_world_step(w.ptr);
    const float down[] = {0, -0.48f, -0.8772685f};
    const float forward[] = {0, 0, -1};
    const float bad[] = {0, std::numeric_limits<float>::quiet_NaN(), 0};
    const float zero[] = {0, 0, 0};
    const auto before = sim_world_state_hash(w.ptr);
    CHECK(sim_world_input_grip(w.ptr, actor, nullptr, SIM_GRIP_BEGIN) == 0);
    CHECK(sim_world_input_grip(w.ptr, actor, bad, SIM_GRIP_BEGIN) == 0);
    CHECK(sim_world_input_grip(w.ptr, actor, zero, SIM_GRIP_BEGIN) == 0);
    CHECK(sim_world_input_grip(w.ptr, SIM_NO_OBJECT, down, SIM_GRIP_BEGIN) == 0);
    CHECK(sim_world_input_grip(w.ptr, actor, down, -1) == 0);
    CHECK(sim_world_state_hash(w.ptr) == before);
    REQUIRE(sim_world_input_grip(w.ptr, actor, down, SIM_GRIP_BEGIN) == 1);
    const auto queued = sim_world_state_hash(w.ptr);
    CHECK(queued != before);
    CHECK(sim_world_input_grip(w.ptr, actor, down, SIM_GRIP_BEGIN) == 0);
    CHECK(sim_world_state_hash(w.ptr) == queued);
    sim_world_step(w.ptr);
    for (int i = 0; i < 30; ++i)
    {
        REQUIRE(sim_world_input_grip(w.ptr, actor, forward, SIM_GRIP_CHARGE) == 1);
        sim_world_step(w.ptr);
    }
    int pan = -1;
    for (int i = 0; i < sim_world_object_count(w.ptr); ++i)
        if (std::string(sim_world_object_prop(w.ptr, i)) == "pan")
            pan = i;
    REQUIRE(pan >= 0);
    float p[3]{}, q[4]{};
    REQUIRE(sim_world_object_pose(w.ptr, pan, p, q) == 1);
    REQUIRE(p[1] > 1.3f);
    const float start = p[2];
    REQUIRE(sim_world_input_grip(w.ptr, actor, forward, SIM_GRIP_THROW) == 1);
    std::unique_ptr<SimWorld, decltype(&sim_world_destroy)> copy(sim_world_clone(w.ptr), sim_world_destroy);
    REQUIRE(copy != nullptr);
    for (int i = 0; i < 3; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy.get());
        CHECK(sim_world_state_hash(w.ptr) == sim_world_state_hash(copy.get()));
    }
    REQUIRE(sim_world_object_pose(w.ptr, pan, p, q) == 1);
    CHECK(start - p[2] > 0.35f);
    CHECK(start - p[2] < 0.45f);
}

TEST_CASE("shake inputs are validated")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 2.0f) == 1);
    CHECK(sim_world_input_shake(w.ptr, 1, 2.0f) == 1); // any existing object may act
    CHECK(sim_world_input_shake(w.ptr, 9999, 2.0f) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, -1.0f) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, SIM_SHAKE_MAX_STRENGTH + 1.0f) == 0);
    CHECK(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, std::numeric_limits<float>::quiet_NaN()) == 0);
    CHECK(sim_world_input_shake(nullptr, SIM_NO_OBJECT, 1.0f) == 0);
}

TEST_CASE("a queued shake is part of the state hash before it is applied")
{
    World a(simtest::roomDesc());
    World b(simtest::roomDesc());
    REQUIRE(a.ptr != nullptr);
    REQUIRE(b.ptr != nullptr);
    sim_world_input_shake(a.ptr, SIM_NO_OBJECT, 2.0f);
    CHECK(sim_world_state_hash(a.ptr) != sim_world_state_hash(b.ptr));
}

namespace
{
// The shipped room's chain, read through the object table: the links top to bottom, then the lamp.
// The numbers repeat room/scene.json on purpose: a change to the chain's data should make this
// test say so.
constexpr float kAnchor[3] = {2.0f, 2.5f, 1.5f};
constexpr float kLinkHalf = 0.05f; // half of link_length 0.1
constexpr float kLampHalf = 0.08f;

struct Chain
{
    std::vector<int32_t> links;
    int32_t lamp = -1;
};

Chain findChain(const World& w)
{
    Chain c;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
    {
        const SimObjectInfo info = infoAt(w, i);
        // The blind's cords are chain links too; they come after the lamp.
        if (info.kind == SIM_OBJECT_CHAIN_LINK && c.lamp < 0)
            c.links.push_back(i);
        else if (std::string(sim_world_object_prop(w.ptr, i)) == "ceiling_lamp")
            c.lamp = i;
    }
    return c;
}

struct Pose
{
    float p[3];
    float q[4];
};

Pose poseOf(const World& w, int32_t index)
{
    Pose r{};
    REQUIRE(sim_world_object_pose(w.ptr, index, r.p, r.q) == 1);
    return r;
}

// The point at `local` (m, in the object's own frame) in world space.
void worldPoint(const Pose& pose, const float local[3], float out[3])
{
    const float x = pose.q[0], y = pose.q[1], z = pose.q[2], w = pose.q[3];
    // v + 2w(u x v) + 2u x (u x v), with u the vector part.
    const float cx = y * local[2] - z * local[1];
    const float cy = z * local[0] - x * local[2];
    const float cz = x * local[1] - y * local[0];
    out[0] = pose.p[0] + local[0] + 2.0f * (w * cx + y * cz - z * cy);
    out[1] = pose.p[1] + local[1] + 2.0f * (w * cy + z * cx - x * cz);
    out[2] = pose.p[2] + local[2] + 2.0f * (w * cz + x * cy - y * cx);
}

float distance(const float a[3], const float b[3])
{
    return std::sqrt((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// The largest gap between the two ends of any joint: the anchor and the first link, each link and
// the next, the last link and the lamp. A joint that holds has a gap of zero; a stretched chain
// shows here. This is the chain's length drift.
float largestJointGap(const World& w, const Chain& c)
{
    float worst = 0.0f;
    const float anchor[3] = {kAnchor[0], kAnchor[1], kAnchor[2]};
    float above[3] = {anchor[0], anchor[1], anchor[2]};
    for (std::size_t i = 0; i <= c.links.size(); ++i)
    {
        const bool lamp = i == c.links.size();
        const float topLocal[3] = {0.0f, lamp ? kLampHalf : kLinkHalf, 0.0f};
        float top[3];
        worldPoint(poseOf(w, lamp ? c.lamp : c.links[i]), topLocal, top);
        worst = std::fmax(worst, distance(above, top));
        if (!lamp)
        {
            const float bottomLocal[3] = {0.0f, -kLinkHalf, 0.0f};
            worldPoint(poseOf(w, c.links[i]), bottomLocal, above);
        }
    }
    return worst;
}

float lampSpeed(const World& w, const Chain& c, const float previous[3])
{
    const Pose now = poseOf(w, c.lamp);
    return distance(now.p, previous) / SIM_STEP_SECONDS;
}
} // namespace

TEST_CASE("the room's lamp hangs at rest from its chain")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const Chain c = findChain(w);
    REQUIRE(c.links.size() == 3);
    REQUIRE(c.lamp >= 0);
    for (int i = 0; i < 300; ++i)
        sim_world_step(w.ptr);
    const Pose lamp = poseOf(w, c.lamp);
    CHECK(lamp.p[0] == doctest::Approx(kAnchor[0]).epsilon(0.001));
    CHECK(lamp.p[2] == doctest::Approx(kAnchor[2]).epsilon(0.001));
    // Three links of 0.1 m plus the lamp's own half height below the anchor, less the stretch of
    // the joints under its weight.
    CHECK(lamp.p[1] == doctest::Approx(kAnchor[1] - 0.3f - kLampHalf).epsilon(0.005));
    CHECK(largestJointGap(w, c) < 0.002f);
}

TEST_CASE("a shaken room swings the lamp, the chain keeps its length, and the lamp settles")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const Chain c = findChain(w);
    REQUIRE(c.lamp >= 0);
    for (int i = 0; i < 120; ++i)
        sim_world_step(w.ptr);
    const Pose before = poseOf(w, c.lamp);

    REQUIRE(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 3.0f) == 1);
    float widest = 0.0f;
    float worstGap = 0.0f;
    for (int i = 0; i < 600; ++i)
    {
        sim_world_step(w.ptr);
        const Pose now = poseOf(w, c.lamp);
        widest = std::fmax(widest, std::fabs(now.p[0] - before.p[0]));
        worstGap = std::fmax(worstGap, largestJointGap(w, c));
    }
    INFO("widest swing ", widest, " m, worst joint gap ", worstGap, " m");
    CHECK(widest > 0.05f);
    CHECK(worstGap < 0.02f);

    // The swing dies away: within a minute the lamp is back under the anchor and not moving.
    float previous[3] = {};
    for (int i = 0; i < 3600; ++i)
    {
        const Pose now = poseOf(w, c.lamp);
        previous[0] = now.p[0];
        previous[1] = now.p[1];
        previous[2] = now.p[2];
        sim_world_step(w.ptr);
    }
    CHECK(lampSpeed(w, c, previous) < 0.01f);
    const Pose after = poseOf(w, c.lamp);
    CHECK(std::fabs(after.p[0] - before.p[0]) < 0.02f);
    CHECK(std::fabs(after.p[2] - before.p[2]) < 0.02f);
    CHECK(largestJointGap(w, c) < 0.002f);
}

TEST_CASE("a character walks under the lamp without touching it")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const Chain c = findChain(w);
    REQUIRE(c.lamp >= 0);
    // The centreline runs through the falling crates. Walk once they have landed.
    for (int i = 0; i < 180; ++i)
        sim_world_step(w.ptr);
    const float feet[3] = {kAnchor[0], 0.05f, kAnchor[2] + 1.0f};
    const SimObjectId who = sim_world_add_character(w.ptr, feet);
    REQUIRE(who != SIM_NO_OBJECT);
    for (int i = 0; i < 65; ++i)
    {
        const SimCharacterInput walk{0.0f, -1.0f, 0.0f, 0u};
        REQUIRE(sim_world_input_character(w.ptr, who, &walk) == 1);
        sim_world_step(w.ptr);
        const Pose lamp = poseOf(w, c.lamp);
        CHECK(lamp.p[1] - kLampHalf > SIM_CHARACTER_HEIGHT + 0.25f);
        CHECK(std::fabs(lamp.p[2] - kAnchor[2]) < 0.01f);
    }
    SimCharacterState player{};
    REQUIRE(sim_world_character_state(w.ptr, who, &player));
    CHECK(player.feet[2] < kAnchor[2] - 0.35f);
}

TEST_CASE("a character jumping into the lamp pushes it aside")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const Chain c = findChain(w);
    REQUIRE(c.lamp >= 0);
    const float feet[3] = {kAnchor[0], 0.05f, kAnchor[2] + 1.0f};
    const SimObjectId who = sim_world_add_character(w.ptr, feet);
    REQUIRE(who != SIM_NO_OBJECT);
    for (int i = 0; i < 60; ++i)
        sim_world_step(w.ptr);
    const Pose before = poseOf(w, c.lamp);
    float widest = 0.0f;
    for (int i = 0; i < 300; ++i)
    {
        const SimCharacterInput walk{0.0f, -1.0f, 0.0f, i == 7 ? SIM_MOVE_JUMP : 0u};
        REQUIRE(sim_world_input_character(w.ptr, who, &walk) == 1);
        sim_world_step(w.ptr);
        widest = std::fmax(widest, std::fabs(poseOf(w, c.lamp).p[2] - before.p[2]));
    }
    CHECK(widest > 0.05f);
    CHECK(largestJointGap(w, c) < 0.01f);
}

TEST_CASE("a clone taken while the lamp swings stays in step with the original")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    for (int i = 0; i < 60; ++i)
        sim_world_step(w.ptr);
    REQUIRE(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 3.0f) == 1);
    for (int i = 0; i < 45; ++i)
        sim_world_step(w.ptr);
    std::unique_ptr<SimWorld, decltype(&sim_world_destroy)> copy(sim_world_clone(w.ptr), sim_world_destroy);
    REQUIRE(copy != nullptr);
    REQUIRE(sim_world_state_hash(copy.get()) == sim_world_state_hash(w.ptr));
    for (int i = 0; i < 600; ++i)
    {
        sim_world_step(w.ptr);
        sim_world_step(copy.get());
        REQUIRE(sim_world_state_hash(copy.get()) == sim_world_state_hash(w.ptr));
    }
}

TEST_CASE("the chain's state is part of the hash: a swinging lamp and a still one differ")
{
    World a(simtest::roomDesc());
    World b(simtest::roomDesc());
    for (int i = 0; i < 60; ++i)
    {
        sim_world_step(a.ptr);
        sim_world_step(b.ptr);
    }
    REQUIRE(sim_world_state_hash(a.ptr) == sim_world_state_hash(b.ptr));
    sim_world_input_shake(a.ptr, SIM_NO_OBJECT, 3.0f);
    sim_world_step(a.ptr);
    sim_world_step(b.ptr);
    CHECK(sim_world_system_hash(a.ptr, "rigid_bodies") != sim_world_system_hash(b.ptr, "rigid_bodies"));
}

namespace
{
// The shipped room's blind, read through the object table. As for the chain, the numbers repeat
// room/scene.json on purpose.
constexpr float kBlindTop[3] = {3.95f, 2.15f, 1.5f};
constexpr float kPitch = 0.12f;
constexpr float kCordReach = 0.48f; // slat half length 0.68 less cord_inset 0.2
constexpr int kSlats = 5;

struct Blind
{
    std::vector<int32_t> slats;    // top to bottom
    std::vector<int32_t> cords[2]; // the -z cord's links, then the +z cord's, top to bottom
};

Blind findBlind(const World& w)
{
    Blind b;
    for (int32_t i = 0; i < sim_world_object_count(w.ptr); ++i)
        if (std::string(sim_world_object_prop(w.ptr, i)) == "blind_slat")
            b.slats.push_back(i);
    // Each slat comes straight after its two cord links.
    for (int32_t slat : b.slats)
    {
        REQUIRE(infoAt(w, slat - 2).kind == SIM_OBJECT_CHAIN_LINK);
        REQUIRE(infoAt(w, slat - 1).kind == SIM_OBJECT_CHAIN_LINK);
        b.cords[0].push_back(slat - 2);
        b.cords[1].push_back(slat - 1);
    }
    return b;
}

// The largest gap between the two ends of any joint in the blind: rail to the first links, each
// link's bottom to its slat, each slat to the next links' tops.
float largestBlindGap(const World& w, const Blind& b)
{
    float worst = 0.0f;
    const float linkTop[3] = {0.0f, kPitch * 0.5f, 0.0f};
    const float linkBottom[3] = {0.0f, -kPitch * 0.5f, 0.0f};
    for (int s = 0; s < 2; ++s)
    {
        const float side = s == 0 ? -kCordReach : kCordReach;
        const float cordOnSlat[3] = {side, 0.0f, 0.0f}; // a slat's long side is its own x
        float above[3] = {kBlindTop[0], kBlindTop[1], kBlindTop[2] + side};
        for (std::size_t i = 0; i < b.slats.size(); ++i)
        {
            float top[3], bottom[3], onSlat[3];
            worldPoint(poseOf(w, b.cords[s][i]), linkTop, top);
            worldPoint(poseOf(w, b.cords[s][i]), linkBottom, bottom);
            worldPoint(poseOf(w, b.slats[i]), cordOnSlat, onSlat);
            worst = std::fmax(worst, distance(above, top));
            worst = std::fmax(worst, distance(bottom, onSlat));
            above[0] = onSlat[0];
            above[1] = onSlat[1];
            above[2] = onSlat[2];
        }
    }
    return worst;
}

// How far a slat's width leans out of level: the world height of its own +z unit vector.
float slatLean(const World& w, int32_t slat)
{
    const Pose p = poseOf(w, slat);
    Pose origin = p;
    origin.p[0] = origin.p[1] = origin.p[2] = 0.0f;
    const float across[3] = {0.0f, 0.0f, 1.0f};
    float out[3];
    worldPoint(origin, across, out);
    return out[1];
}
} // namespace

TEST_CASE("the room's blind hangs from its rail on two cords, each slat at its pitch and tilt")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const Blind b = findBlind(w);
    REQUIRE(b.slats.size() == kSlats);
    std::vector<float> lean;
    for (int32_t slat : b.slats)
        lean.push_back(slatLean(w, slat));
    for (int i = 0; i < 300; ++i)
        sim_world_step(w.ptr);
    for (int i = 0; i < kSlats; ++i)
    {
        INFO("slat ", i);
        const Pose p = poseOf(w, b.slats[static_cast<std::size_t>(i)]);
        CHECK(p.p[0] == doctest::Approx(kBlindTop[0]).epsilon(0.002));
        CHECK(p.p[2] == doctest::Approx(kBlindTop[2]).epsilon(0.002));
        CHECK(p.p[1] == doctest::Approx(kBlindTop[1] - kPitch * static_cast<float>(i + 1)).epsilon(0.005));
        // Hung tilted, and still tilted the same way once settled.
        CHECK(std::fabs(lean[static_cast<std::size_t>(i)]) > 0.2f);
        CHECK(slatLean(w, b.slats[static_cast<std::size_t>(i)]) ==
              doctest::Approx(lean[static_cast<std::size_t>(i)]).epsilon(0.1));
    }
    CHECK(largestBlindGap(w, b) < 0.002f);
}

TEST_CASE("a shaken room swings the blind, the cords keep their length, and the slats settle")
{
    World w(simtest::roomDesc());
    REQUIRE(w.ptr != nullptr);
    const Blind b = findBlind(w);
    REQUIRE(b.slats.size() == kSlats);
    for (int i = 0; i < 120; ++i)
        sim_world_step(w.ptr);
    const int32_t bottom = b.slats.back();
    const Pose before = poseOf(w, bottom);

    REQUIRE(sim_world_input_shake(w.ptr, SIM_NO_OBJECT, 3.0f) == 1);
    float widest = 0.0f;
    float worstGap = 0.0f;
    for (int i = 0; i < 600; ++i)
    {
        sim_world_step(w.ptr);
        const Pose now = poseOf(w, bottom);
        widest = std::fmax(widest, distance(now.p, before.p));
        worstGap = std::fmax(worstGap, largestBlindGap(w, b));
    }
    INFO("widest swing ", widest, " m, worst joint gap ", worstGap, " m");
    CHECK(widest > 0.02f);
    CHECK(worstGap < 0.02f);

    for (int i = 0; i < 3600; ++i)
        sim_world_step(w.ptr);
    const Pose settled = poseOf(w, bottom);
    sim_world_step(w.ptr);
    CHECK(distance(poseOf(w, bottom).p, settled.p) / SIM_STEP_SECONDS < 0.01f);
    CHECK(std::fabs(settled.p[0] - before.p[0]) < 0.02f);
    CHECK(std::fabs(settled.p[2] - before.p[2]) < 0.02f);
    CHECK(largestBlindGap(w, b) < 0.002f);
}
