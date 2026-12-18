#pragma once

#include "core/vec3.hpp"
#include "sim/sim.h"

namespace sim
{
struct QueryHit
{
    SimObjectId object = SIM_NO_OBJECT;
    float fraction = 1.0f; // along the displacement, 0..1
    Vec3 position;         // contact point
    Vec3 normal;           // unit, pointing out of the hit object toward the caster
};

// Questions about where solid things are. Declared here so any system can ask them; one system
// answers them (today rigid_bodies, with Jolt). A system that only needs to know whether a path
// is blocked depends on this interface and never on the physics library.
//
// Answers describe the world as of the end of the previous step. Queries are const: asking never
// changes the simulation.
class CollisionQueries
{
public:
    virtual ~CollisionQueries() = default;

    // First solid object along origin -> origin + displacement, skipping `ignore`.
    virtual bool raycast(const Vec3& origin, const Vec3& displacement, SimObjectId ignore, QueryHit& out) const = 0;

    // Sweeps an upright capsule (cylinder half height `halfHeight`, radius `radius`, centred on
    // `centre`) along `displacement` and reports the first contact that opposes the motion.
    // Contacts the capsule is moving away from, including ones it already touches, are skipped,
    // so a body resting on the floor can still walk.
    virtual bool castCapsule(const Vec3& centre, float radius, float halfHeight, const Vec3& displacement,
                             SimObjectId ignore, QueryHit& out) const = 0;
};
} // namespace sim
