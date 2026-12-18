#pragma once

#include "core/vec3.hpp"
#include "scene/scene.hpp"
#include "sim/sim.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sim
{
// Body settings a bundle cannot state: the collision engine's own defaults.
constexpr float kBundleFriction = 0.2f;
constexpr float kBundleConvexRadius = 0.05f; // m, capped at the smallest half extent when the body is made

// Limits a scene may not exceed. They bound parse time and every allocation a scene can ask for.
constexpr std::size_t kMaxSceneBytes = SIM_SCENE_MAX_BYTES;
constexpr std::size_t kMaxSceneProps = 512;
constexpr std::size_t kMaxSceneMaterials = 64;
constexpr std::int32_t kMaxSceneBodies = 4096;
constexpr std::int64_t kMaxSceneCells = std::int64_t{1} << 24; // two int32 buffers: 128 MiB
constexpr std::int32_t kMinHeatC = -100;                        // ambient and source limits, degrees C
constexpr std::int32_t kMaxHeatC = 1000;
constexpr std::int32_t kMaxSourceC = 100;                       // |source amount| per step, degrees C
constexpr std::int64_t kMaxCapacityMg = 1000000000;             // 1 tonne of water per holder

// What a thing is made of. Every value is an integer in a documented unit.
struct MaterialDesc
{
    std::string id;
    std::int32_t densityKgM3 = 1000;
    std::int32_t specificHeatJKgK = 1000;
    std::int64_t capacityMg = 0;       // water it can hold; 0 means it holds none
    std::int32_t rateMgPerStep = 0;    // most water it exchanges with the air per step
    bool film = false;                 // a surface film that a wipe can take off (a pane)
    bool wipes = false;                // takes water off films when wiped over them (a towel)
    bool hasSurfaceC = false;          // surface held at a fixed temperature (glass against outdoors)
    std::int32_t surfaceC = 0;         // whole degrees Celsius
    std::int32_t airCouplingWM2K = 0;  // W/(m^2 K) to the room air; 0: the room-wide exchange divisor
};

// One thing in the room: a collision shape, a material and the water it starts with.
struct PropDesc
{
    std::string id; // stable instance id; also the order water transfers are settled in
    SimObjectKind kind = SIM_OBJECT_PROP;
    std::string material;
    std::int32_t materialIndex = -1;
    SimShape shape = SIM_SHAPE_BOX;
    Vec3 extents;
    bool isStatic = false;
    Vec3 position;
    Vec3 axis{0.0f, 1.0f, 0.0f};
    float angle = 0.0f; // radians about `axis`; the rigid body system turns it into a rotation
    std::int64_t waterMg = 0;
    // Starting temperature in whole degrees C, -100..1000, for a prop that has one. INT32_MIN when
    // the scene gives none, which means the prop starts at the room's ambient temperature.
    std::int32_t initialC = INT32_MIN;
    // An open vessel (a pan): its water is not held by the material. 0 means the prop is no vessel.
    std::int32_t exposedAreaCm2 = 0; // 0 uses the collision surface
    std::int64_t vesselCapacityMg = 0;     // most water it holds
    std::int32_t vesselEvaporationMgPerStep = 0; // most it loses to the air per step below boiling
};

// The in-memory form of a scene file: everything a world is created from.
struct Scene
{
    Scene();
    std::int32_t latent;
    std::int32_t absorbPermille;
    std::int32_t exchangeDivisor;
    std::int32_t airCapacity;
    std::int32_t saturationAt20;
    std::int32_t reachMm;
    std::int32_t boilC;      // whole degrees Celsius at which water in a vessel stops warming and turns to vapour
    std::int32_t waterHeat;  // J/(kg K), specific heat of liquid water
    std::int32_t wallCoupling; // W/(m^2 K), heat a vessel's floor hands to the water it holds
    SimWorldDesc desc{};
    std::int32_t maxBodies = 1024; // rigid body capacity, mirrors of characters included
    std::int32_t humidityPermille = 0; // starting air vapour as a share of saturation
    bool open = false;                 // vapour leaves the room
    std::int32_t exportPermille = 0;   // share of the air's vapour that leaves per step when open
    std::vector<MaterialDesc> materials;
    std::vector<PropDesc> props;
    std::uint64_t digest = 0; // hash of the canonical values above, set by finishScene()
};

// Parses and validates scene bytes. On failure returns false and `error` starts with a field path.
bool parseScene(const char* bytes, std::size_t size, Scene& out, std::string& error);

// Checks ranges, references and resource counts. Used for parsed scenes and for the scene built
// from a SimWorldDesc.
bool validateScene(Scene& scene, std::string& error);

// The water-side scene for a world made from content files: one prop per placement, in placement
// order. Content files carry no water data the moisture system can use yet, so every prop starts
// dry and the air starts at the defaults in content/defaults/moisture.json. `content` may be null
// (a bare grid).
Scene sceneFromContent(const SimWorldDesc& desc, const scene::Scene* content);

// The placement-side scene for a world made from a bundle, so one system builds the bodies for
// both ways of describing a room. One placement per bundle prop, in order, with no room shell
// (a bundle lists its walls as props).
scene::Scene contentFromBundle(const Scene& bundle);

// Hash of every simulation value, independent of key order, whitespace and visual data.
std::uint64_t sceneDigest(const Scene& scene);
} // namespace sim
