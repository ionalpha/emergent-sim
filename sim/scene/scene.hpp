#pragma once

#include "core/hash.hpp"
#include "core/vec3.hpp"
#include "sim/sim.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The scene description: the resolved form of content/ that a world is created from. Hand-made
// scenes and generator output both end up here, and systems read the parts they need while the
// world is created. Nothing in this header knows about files; loader.cpp builds a Scene from the
// bytes a host hands over. Every number a tuner might change lives here, never in a system.
namespace sim::scene
{
// Upper bound per axis. Keeps every cell index inside int32 with room to spare and bounds the
// allocation a bad description can request.
constexpr std::int32_t kMaxCellsPerAxis = 512;
// The largest gravity component a scene may ask for, m/s^2.
constexpr float kMaxGravity = 1000.0f;

// What a thing is made of (material.json). Only the physical half is here; textures are the
// host's.
struct Material
{
    std::string id;
    float density = 0.0f;     // kg/m^3
    float friction = 0.0f;    // dimensionless coefficient, 0..10
    float restitution = 0.0f; // dimensionless, 0..1
    // Measured values. A material without a measurement leaves them empty, and no system may
    // invent a number for a missing one.
    std::optional<float> conductivity;        // W/(m K)
    std::optional<float> specificHeat;        // J/(kg K)
    std::optional<float> ignitionTemperature; // K
    std::optional<float> waterCapacity;       // kg of water held per kg of dry material
    std::optional<float> waterReleaseRate;    // 1/s, fraction of the held water that can leave per second
    std::string source;                       // where the numbers come from
    std::string licence;                      // SPDX id of the licence the numbers are shared under
};

// A prop that holds liquid water: a glass, a jug, a kettle. Water in the room is always held by
// something like this, never a room-wide pool. The moisture system reads these when it exists;
// until then they are carried and hashed so two peers with different data are told apart.
struct Container
{
    float capacityG = 0.0f; // grams of liquid water the container holds when full
    float contentsG = 0.0f; // grams of liquid water in it when the scene starts, <= capacityG
    Vec3 openingAt;         // m, centre of the opening in the prop's own frame (origin at the box centre)
    Vec3 openingDir;        // unit vector pointing out of the opening, in the prop's own frame
};

// A prop that is a cooking hob: switched on and off by a player, and while on it warms whatever
// rests on its top face.
struct Hob
{
    float powerW = 0.0f;   // W handed to each object resting on it while on
    float maxC = 0.0f;     // degrees Celsius: the surface temperature; a resting object is never warmed past it
    float reachM = 0.0f;   // m, farthest a character's centre may be from the hob's centre and still switch it
    float contactM = 0.0f; // m, how far above or below the top face an object's bottom face may be and still rest on it
};

// One object kind (prop.json): its collision box, material and how it moves.
struct Prop
{
    std::string id;
    SimObjectKind kind = SIM_OBJECT_PROP;
    std::uint32_t material = 0; // index into Scene::materials
    bool isStatic = false;
    bool continuous = false;    // dynamic only: sweep the motion so thin objects cannot tunnel
    Vec3 half;                  // collision box half extents, m
    float convexRadius = 0.0f;  // m, rounding of the box edges the collision engine uses, <= smallest half extent
    std::optional<float> heatSource; // degrees Celsius added per step to the cell holding the centre
    std::optional<Container> container; // present when the prop holds liquid water
    std::optional<Hob> hob;             // present when the prop is a hob
};

struct Placement
{
    std::uint32_t prop = 0; // index into Scene::props
    Vec3 at;                // centre of the collision box, m
    Vec3 axis;              // unit vector the rotation turns about
    float radians = 0.0f;   // rotation about `axis`, right-handed
};

// The room shell: a floor, ceiling and four walls around the grid.
struct Shell
{
    std::uint32_t material = 0;
    float thickness = 0.0f;    // m, outside the grid
    float convexRadius = 0.0f; // m, as for Prop
};

// A lamp hanging from a point on a chain of rigid links (a "chains" entry of a scene). Each link
// is joined to the one above by a constraint, the first to a fixed point in the world, and the lamp
// to the last. Links are created top to bottom, then the lamp, after the scene's placements.
struct Chain
{
    Vec3 anchor;                  // m, world point the top of the chain is fixed to
    std::uint32_t links = 0;      // number of links, 1..64
    float linkLength = 0.0f;      // m, joint to joint
    float linkHalfWidth = 0.0f;   // m, half the side of a link's square cross section
    float linkMass = 0.0f;        // kg per link
    std::uint32_t linkMaterial = 0; // index into Scene::materials: friction and restitution of a link
    std::uint32_t lamp = 0;       // index into Scene::props: the body hung from the last link
    bool swingTwist = false;      // false: ball joints. true: swing-twist joints limited to `swingLimit`
    float swingLimit = 0.0f;      // radians, half cone angle and twist limit of a swing-twist joint
    float damping = 0.0f;         // 1/s, linear and angular damping of every body in the chain
};

struct Scene
{
    std::string id;
    std::int32_t cellsX = 0;
    std::int32_t cellsY = 0;
    std::int32_t cellsZ = 0;
    float cellSize = 0.0f;         // m
    std::int32_t ambientHeat = 0;  // 16.16 degrees Celsius
    std::int32_t conductivity = 0; // heat kernel k
    std::int32_t divisor = 0;      // heat kernel d
    float gravity[3] = {0.0f, 0.0f, 0.0f}; // m/s^2
    // Material of the kinematic bodies that stand in for objects other systems move (characters).
    std::uint32_t foreignMaterial = 0;
    std::optional<Shell> shell;
    // Steps a prop takes to give up (or take) a share of its temperature difference with the air.
    // Absent: the moisture defaults in content/defaults/moisture.json apply.
    std::optional<std::int32_t> exchangeDivisor;

    // Only what the scene places, in order of first use, so extra files in a bundle change nothing.
    std::vector<Material> materials;
    std::vector<Prop> props;
    std::vector<Placement> placements; // in the order the objects are created, after the shell
    std::vector<Chain> chains;         // hanging lamps, created after the placements

    // The one heat source: the cell holding the centre of the placed prop with a heat source.
    std::int32_t sourceX = -1;
    std::int32_t sourceY = -1;
    std::int32_t sourceZ = -1;
    std::int32_t sourceAmount = 0; // 16.16 degrees Celsius per step

    // Number of objects a world gets from this scene: the shell (6), the placements, and for each
    // chain its links and its lamp.
    std::size_t objectCount() const
    {
        std::size_t n = (shell ? 6u : 0u) + placements.size();
        for (const Chain& c : chains)
            n += c.links + 1u;
        return n;
    }
    std::uint64_t hash() const;
    // The numeric world description for this scene, with `scene` left null for the caller to set.
    SimWorldDesc worldDesc() const;
};

// One content file as the host read it.
struct File
{
    std::int32_t kind; // SimContentKind
    std::string_view text;
};

// Builds the scene `sceneId` from `files`. Every file is parsed and checked, used or not. Returns
// false and says which file and field was wrong in `error`.
bool load(const std::vector<File>& files, std::string_view sceneId, Scene& out, std::string& error);
} // namespace sim::scene

// The opaque handle behind the C API.
struct SimScene
{
    sim::scene::Scene scene;
};
