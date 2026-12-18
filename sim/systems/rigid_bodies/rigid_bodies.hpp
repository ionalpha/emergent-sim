#pragma once

#include "sim/rigid_bodies.h"
#include "world/system.hpp"

#include <memory>

namespace sim
{
// Rigid bodies stepped by Jolt, built with CROSS_PLATFORM_DETERMINISTIC.
//
// Shares through the world:
// - adds the room shell and loose objects to the object table and writes their poses each step;
// - mirrors every object another system owns (a character) as a kinematic body that follows the
//   owner's pose, so loose objects collide with it and get pushed;
// - answers the world's collision queries.
//
// Determinism rules followed here: one fixed step size, single-threaded job system, bodies
// created in a fixed order and always visited by our own index (never Jolt's active-body order),
// and query results chosen by a total order rather than by collection order.
class RigidBodiesSystem final : public System, public CollisionQueries
{
public:
    explicit RigidBodiesSystem(SystemContext& context);
    ~RigidBodiesSystem() override;
    RigidBodiesSystem(const RigidBodiesSystem&) = delete;
    RigidBodiesSystem& operator=(const RigidBodiesSystem&) = delete;

    void step(WorldState& world) override;
    void hashState(Hasher& hasher) const override;
    bool restoreFrom(const System& source) override;

    // False if the scene's room did not fit (more props than limits.max_bodies). The factory then
    // refuses to create the system.
    bool ready() const;

    // m: how near a character must be to switch the motor in row `row` of the world's drives; 0 if
    // only a world event may switch it or the row does not exist.
    float switchReach(int row) const;

    // The scene's power cords, for the C API in sim/rigid_bodies.h.
    bool curtain(int32_t index, SimCurtain& out) const;
    int32_t cableCount() const;
    bool cable(int32_t index, SimCable& out) const;
    bool isPlug(SimObjectId plug) const;

    bool raycast(const Vec3& origin, const Vec3& displacement, SimObjectId ignore, QueryHit& out) const override;
    bool castCapsule(const Vec3& centre, float radius, float halfHeight, const Vec3& displacement,
                     SimObjectId ignore, QueryHit& out) const override;

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};
} // namespace sim
