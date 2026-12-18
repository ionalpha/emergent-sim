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
    std::optional<float> airCoupling;         // W/(m^2 K), heat a surface hands to the room air; absent: the room-wide divisor
    std::string source;                       // where the numbers come from
    std::string licence;                      // SPDX id of the licence the numbers are shared under
};

// A name an aspect is known by, resolved once at load: the 32-bit FNV-1a hash of the name. Stored
// prop data and the state hash use the id, never the string.
using AspectId = std::uint32_t;

constexpr AspectId aspectId(std::string_view name)
{
    AspectId h = 2166136261u;
    for (char c : name)
        h = (h ^ static_cast<std::uint8_t>(c)) * 16777619u;
    return h;
}

// One aspect block of a prop, as the system that owns it read it: `size` bytes of that system's
// own plain data at `offset` in Prop::bytes. Only the owner knows how to read the bytes.
struct AspectBlock
{
    AspectId id = 0;
    std::uint32_t offset = 0;
    std::uint32_t size = 0;
};

// One object kind (prop.json): its collision box, material and the aspects it carries. The
// `body` fields are held flat because the loader, the rigid body system and the bundle all use
// them; every other aspect is a block of its owner's bytes.
struct Prop
{
    std::string id;
    // Set by a bundle only: SIM_OBJECT_ROOM for a wall or floor, otherwise SIM_OBJECT_PROP.
    SimObjectKind kind = SIM_OBJECT_PROP;
    std::uint32_t material = 0; // index into Scene::materials
    bool isStatic = false;      // body.static
    bool continuous = false;    // body.continuous: dynamic only, sweep the motion so thin objects cannot tunnel
    SimShape shape = SIM_SHAPE_BOX;
    Vec3 half;                  // body.collision: local half extents, m
    float convexRadius = 0.0f;  // body.convex_radius: m, rounding of the box edges, <= smallest half extent
    std::vector<AspectBlock> blocks;
    std::vector<std::uint8_t> bytes;

    bool has(AspectId wanted) const
    {
        for (const AspectBlock& b : blocks)
            if (b.id == wanted)
                return true;
        return false;
    }
    // The bytes of the block named `wanted`, or null if the prop carries none. `size` is set when found.
    const std::uint8_t* aspect(AspectId wanted, std::size_t* size = nullptr) const
    {
        for (const AspectBlock& b : blocks)
        {
            if (b.id == wanted)
            {
                if (size)
                    *size = b.size;
                return bytes.data() + b.offset;
            }
        }
        return nullptr;
    }
};

struct Placement
{
    std::uint32_t prop = 0; // index into Scene::props
    Vec3 at;                // centre of the collision box, m
    Vec3 axis;              // unit vector the rotation turns about
    float radians = 0.0f;   // rotation about `axis`, right-handed
    // Grams of liquid water the prop starts with, in place of its own contents_g. Only for a prop
    // with a container, and not more than its capacity_g.
    std::optional<float> contentsG;
    // Only the loader reads it (joints store indices), so it is not hashed.
    std::string name;
};

// A motor on a hinge (a joint's "motor" block).
struct Motor
{
    enum class Mode : std::uint8_t
    {
        Speed = 0, // turns body b at `speed` rad/s about the hinge axis, relative to body a
        Sweep = 1, // swings body b between `sweepMin` and `sweepMax` at `speed` rad/s, reversing at each end
    };
    Mode mode = Mode::Speed;
    float speed = 0.0f;     // rad/s: the target speed, or the sweep rate
    float maxTorque = 0.0f; // N m, the most the motor applies to reach its target
    float sweepMin = 0.0f;  // rad, Sweep only
    float sweepMax = 0.0f;  // rad, Sweep only
    bool on = true;         // as the world is created
    // Sweep only: index into Scene::joints of a Speed motor whose measured speed, as a share of its
    // target, scales the sweep rate (a gearbox off the rotor). -1: the sweep runs at `speed` while on.
    std::int32_t gearedTo = -1;
    // m: a character whose centre is within this distance of body b may switch the motor. 0: only a
    // world event (SIM_NO_OBJECT) may.
    float switchReach = 0.0f;
    // Index into Scene::placements of a prop with a power load: the motor runs only while the power
    // system gives that prop a share above zero, with its torque scaled by the share. -1: no power needed.
    std::int32_t poweredBy = -1;
};

// A "joints" entry: body b turns relative to body a about `axis` through `at`, in world space as placed.
struct Joint
{
    static constexpr std::uint32_t kWorld = 0xFFFFFFFFu;
    std::uint32_t a = kWorld;   // index into Scene::placements, or kWorld
    std::uint32_t b = 0;        // index into Scene::placements; never static
    Vec3 at;                    // m, world point on the hinge axis
    Vec3 axis;                  // unit vector, world space
    bool limited = false;
    float limitMin = 0.0f;      // rad
    float limitMax = 0.0f;      // rad
    float friction = 0.0f;      // N m, torque that resists turning when the motor is off or short
    std::optional<Motor> motor;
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

// A slatted blind (a "blinds" entry of a scene): slats hung one under another on two cords from a
// fixed rail. Each cord is a chain of links, one link per slat: the first joined to the world at the
// rail, each slat joined to the bottom of the two links above it and to the top of the two below.
// Slats are created top to bottom; each slat's two cord links (the -along one first) come before it.
// Created after the chains.
struct Blind
{
    Vec3 top;                     // m, world point at the middle of the rail the cords hang from
    bool alongZ = false;          // false: slats run along world x. true: along world z
    std::uint32_t slat = 0;       // index into Scene::props: one slat, its long side on its own x
    std::uint32_t slats = 0;      // number of slats, 1..64
    float pitch = 0.0f;           // m, cord length from the rail to the first slat and slat to slat
    float tilt = 0.0f;            // radians, each slat's turn about its long axis as hung
    float cordInset = 0.0f;       // m, from each end of a slat to its cord
    float linkHalfWidth = 0.0f;   // m, half the side of a cord link's square cross section
    float linkMass = 0.0f;        // kg per cord link
    std::uint32_t linkMaterial = 0; // index into Scene::materials
    bool swingTwist = false;      // as for Chain
    float swingLimit = 0.0f;      // radians, as for Chain
    float damping = 0.0f;         // 1/s, linear and angular damping of every body in the blind
};

// One end of a cable: a point on a placed prop and the power port the cable meets there.
struct CableEnd
{
    std::uint32_t place = 0; // index into Scene::placements
    Vec3 at;                 // m, in the prop's own frame (origin at its box centre, axes as the box)
    std::string port;        // id of a port in the prop's `power` aspect
};

// A power cord (a "cables" entry of a scene): a chain of thin links from a point on an appliance to
// a plug seated in a socket. The first link is joined to the appliance for good; the plug is joined
// to the socket by a seat that lets go when the cord pulls on it harder than `breakForceN`, and that
// a character may open or close. The links are laid from the appliance point through `via` to the
// seat at creation, evenly along that path, and the plug fills the last stretch. Created after the
// blinds, links first, then the plug.
struct Cable
{
    CableEnd appliance;           // where the cord is fixed; its port is the load the cord feeds
    CableEnd socket;              // where the plug seats; must be a static prop; its port supplies
    std::vector<Vec3> via;        // m, world points the cord is laid through, 0..8
    std::uint32_t links = 0;      // number of links, 1..64
    float linkHalfWidth = 0.0f;   // m, half the side of a link's square cross section
    float linkMass = 0.0f;        // kg per link
    std::uint32_t linkMaterial = 0; // index into Scene::materials
    std::uint32_t plug = 0;       // index into Scene::props: the plug body, its long side on its own y
    float damping = 0.0f;         // 1/s, linear and angular damping of every link and the plug
    float breakForceN = 0.0f;     // N, pull on the seat above which the plug comes out
    float reachM = 0.0f;          // m, farthest a character's centre may be from the plug to pull or seat it
    float seatM = 0.0f;           // m, farthest the plug's tip may be from the seat for a character to seat it
    float seatSpeed = 0.0f;       // m/s, how fast a character carries the plug to the socket to seat it
};

struct Curtain
{
    Vec3 top; // centre of the fixed top edge, in metres along the Z wall span
    float width, drop, fold;
    float density, drag, damping, shear, bend;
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
    std::vector<Curtain> curtains;
    std::vector<Blind> blinds;         // slatted blinds, created after the chains
    std::vector<Joint> joints;         // hinges between placements, created after the blinds
    std::vector<Cable> cables;         // power cords, created after the blinds

    // The one heater that warms the air: the cell holding the centre of the placed prop. Derived by
    // the heater aspect's placement hook: sourceAmount is its watts as degrees per step in a cell this size.
    std::int32_t sourceX = -1;
    std::int32_t sourceY = -1;
    std::int32_t sourceZ = -1;
    std::int32_t sourceAmount = 0; // 16.16 degrees Celsius per step while on
    std::int32_t airHeater = -1;   // slot (see placementsWith) of the heater that warms the air, or -1
    bool airHeaterSwitched = false;
    std::optional<float> airHeaterMaxC; // degrees Celsius

    // For each aspect some placed prop carries, the placements whose prop has it, in placement
    // order. A system walks its own aspect's list and never the whole placement list; a placement's
    // position in the list is its slot in that system's dense arrays.
    struct AspectUsers
    {
        AspectId id = 0;
        std::vector<std::uint32_t> placements;
    };
    std::vector<AspectUsers> users;
    const std::vector<std::uint32_t>* placementsWith(AspectId wanted) const
    {
        for (const AspectUsers& u : users)
            if (u.id == wanted)
                return &u.placements;
        return nullptr;
    }

    // Number of objects a world gets from this scene: the shell (6), the placements, and for each
    // chain its links and its lamp, for each blind its slats and two cord links per slat, and for
    // each cable its links and its plug.
    std::size_t objectCount() const
    {
        std::size_t n = (shell ? 6u : 0u) + placements.size();
        for (const Chain& c : chains)
            n += c.links + 1u;
        for (const Blind& b : blinds)
            n += 3u * b.slats;
        for (const Cable& c : cables)
            n += c.links + 1u;
        return n + curtains.size();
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
// The aspects come from the default registry (every system's declared aspects).
bool load(const std::vector<File>& files, std::string_view sceneId, Scene& out, std::string& error);

class AspectRegistry;
// The same with a registry the caller built, so a test can add an aspect of its own.
bool load(const std::vector<File>& files, std::string_view sceneId, Scene& out, std::string& error,
          const AspectRegistry& aspects);
} // namespace sim::scene

// The opaque handle behind the C API.
struct SimScene
{
    sim::scene::Scene scene;
};
