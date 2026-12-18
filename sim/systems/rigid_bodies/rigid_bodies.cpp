#include "rigid_bodies.hpp"

#include "sim/characters.h"
#include "world/world.hpp"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyFilter.h>
#include <Jolt/Physics/Body/BodyLock.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayerInterfaceTable.h>
#include <Jolt/Physics/Collision/BroadPhase/ObjectVsBroadPhaseLayerFilterTable.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Collision/ObjectLayerPairFilterTable.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/PointConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/SoftBody/SoftBodyCreationSettings.h>
#include <Jolt/Physics/SoftBody/SoftBodyMotionProperties.h>
#include <Jolt/Physics/SoftBody/SoftBodySharedSettings.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace sim
{
namespace
{
// A StateRecorder whose only job is to feed every byte Jolt saves straight into a Hasher. The
// bytes and their order are exactly what StateRecorderImpl would have stored, so the hash is the
// same as hashing its GetData(), without building the stringstream and the string copy of it.
class HashRecorder final : public JPH::StateRecorder
{
public:
    explicit HashRecorder(Hasher& hasher) : m_hasher(hasher) {}

    void WriteBytes(const void* data, size_t size) override
    {
        m_hasher.bytes(data, size);
    }
    // A hashing recorder is never read back; a caller that tries has made a mistake.
    void ReadBytes(void*, size_t) override { m_failed = true; }
    bool IsEOF() const override { return false; }
    bool IsFailed() const override { return m_failed; }

private:
    Hasher& m_hasher;
    bool m_failed = false;
};

namespace Layers
{
constexpr JPH::ObjectLayer Static = 0;
constexpr JPH::ObjectLayer Moving = 1;
constexpr JPH::uint Count = 2;
} // namespace Layers

// Jolt's type registry is global; register once and keep it for the life of the process.
void ensureJoltRegistered()
{
    static std::once_flag once;
    std::call_once(once, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

JPH::Vec3 toJolt(const Vec3& v)
{
    return JPH::Vec3(v.x, v.y, v.z);
}

JPH::Quat toJolt(const Quat& q)
{
    return JPH::Quat(q.x, q.y, q.z, q.w);
}

Vec3 fromJolt(JPH::Vec3Arg v)
{
    return {v.GetX(), v.GetY(), v.GetZ()};
}

Quat fromJolt(JPH::QuatArg q)
{
    return {q.GetX(), q.GetY(), q.GetZ(), q.GetW()};
}

// What a scene says about one body. Values come from material.json and prop.json; nothing here
// has a default of its own.
struct BodyParams
{
    float density;      // kg/m^3
    float friction;
    float restitution;
    float convexRadius; // m
    bool continuous;    // sweep the motion so thin objects cannot tunnel
    float mass = 0.0f;  // kg; above 0 replaces the mass the density and box volume give
    float damping = -1.0f; // 1/s, linear and angular; below 0 keeps the collision engine's default
    JPH::CollisionGroup group; // bodies of one chain share a group so they do not collide with each other
    bool allowSleeping = true; // false for a body a motor turns: a slow sweep would otherwise fall asleep
    bool carried = false; // may turn kinematic while a character carries it (a plug)
};

// Every constraint runs this many solver iterations whatever the world's own setting, so the
// result never depends on what else is in the island. The chain is a long, light-to-heavy stack of
// bodies and needs more than the engine's default of 10 and 2 to stay at its length.
constexpr JPH::uint kJointVelocitySteps = 40;
constexpr JPH::uint kJointPositionSteps = 10;

// Collision group ids of bodies joined by scene joints start here, one id per set of joined bodies,
// so they never share an id with a chain or blind (which use 0).
constexpr JPH::CollisionGroup::GroupID kJointGroupBase = 1000;
// Ids reach the step as a float input value, which is exact only below 2^24.
constexpr SimObjectId kMaxEncodableId = 1u << 24;

// A scene joint as built, and the motor row it drives (-1: no motor).
struct HingeRecord
{
    JPH::Ref<JPH::HingeConstraint> constraint;
    std::int32_t drive = -1;
    std::optional<scene::Motor> motor;
};

// A Jolt body and the object it stands for.
struct BodyRecord
{
    JPH::BodyID body;
    std::size_t objectIndex;
    bool owned; // false: a kinematic mirror of an object another system moves
};

// One power cord as built. Everything here is derived from the scene at creation and the same on
// every machine; what changes (whether the plug is seated) is the seat constraint's enabled flag,
// which Jolt saves with the rest of its state, and WorldState::plugSeated.
struct CableRecord
{
    JPH::Ref<JPH::FixedConstraint> seat; // plug to socket; disabled while the plug is out
    JPH::BodyID plug;
    std::size_t plugIndex = 0;      // object table index of the plug
    std::size_t applianceIndex = 0; // object table index of the appliance
    std::size_t socketIndex = 0;    // object table index of the socket
    std::size_t firstLinkIndex = 0; // object table index of the link joined to the appliance
    std::uint32_t links = 0;
    Vec3 seatPoint;                 // m, world: where the plug's tip sits when seated
    Vec3 tipLocal;                  // m, the plug's tip in its own frame
    Vec3 seatedPosition;            // m, the plug's centre when seated
    Quat seatedRotation;            // the plug's rotation when seated
    float breakImpulse = 0.0f;      // N s: the seat's pull over one step above which the plug comes out
    float reachM = 0.0f;
    float seatM = 0.0f;
    float seatSpeed = 0.0f;         // m/s, how fast seating carries the plug to the socket
};

// WorldState::plugSeated values.
constexpr std::uint8_t kPlugOut = 0;
constexpr std::uint8_t kPlugSeated = 1;
constexpr std::uint8_t kPlugSeating = 2; // being carried to the socket; not yet connected
} // namespace

struct RigidBodiesSystem::Impl
{
    JPH::BroadPhaseLayerInterfaceTable broadPhaseLayers{Layers::Count, 2};
    JPH::ObjectLayerPairFilterTable objectPairs{Layers::Count};
    std::unique_ptr<JPH::ObjectVsBroadPhaseLayerFilterTable> objectVsBroadPhase;
    JPH::TempAllocatorImpl tempAllocator{8 * 1024 * 1024};
    JPH::JobSystemSingleThreaded jobs{JPH::cMaxPhysicsJobs};
    JPH::PhysicsSystem system;

    SystemId self = 0;
    WorldState* world = nullptr;
    struct Grip
    {
        SimObjectId actor;
        SimObjectId object;
        std::uint32_t charge;
        int vertex = -1;
    };
    std::vector<Grip> grips;
    std::vector<BodyRecord> bodies; // in creation order
    std::vector<CableRecord> cables; // in scene order, parallel to WorldState::plugSeated
    std::size_t objectsSeen = 0;    // object table entries already considered for mirroring
    // Settings for the kinematic mirrors of other systems' objects. Absent without a scene, and
    // the mirrors then use the collision engine's own values.
    std::optional<BodyParams> foreign;
    bool ready = false; // the scene's room was built in full
    std::vector<HingeRecord> hinges; // scene joints, in scene order
    std::vector<std::size_t> driveHinge; // for each row of world->drives, its index in `hinges`

    explicit Impl(std::int32_t maxBodies)
    {
        broadPhaseLayers.MapObjectToBroadPhaseLayer(Layers::Static, JPH::BroadPhaseLayer(0));
        broadPhaseLayers.MapObjectToBroadPhaseLayer(Layers::Moving, JPH::BroadPhaseLayer(1));
        objectPairs.EnableCollision(Layers::Moving, Layers::Static);
        objectPairs.EnableCollision(Layers::Moving, Layers::Moving);
        objectVsBroadPhase = std::make_unique<JPH::ObjectVsBroadPhaseLayerFilterTable>(
            broadPhaseLayers, 2, objectPairs, Layers::Count);
        const JPH::uint capacity = static_cast<JPH::uint>(maxBodies);
        const JPH::uint pairs = std::max<JPH::uint>(1024u, capacity);
        system.Init(capacity, 0, pairs, pairs, broadPhaseLayers, *objectVsBroadPhase, objectPairs);
    }

    // `params` is null for a mirror made without a scene.
    JPH::BodyID createBody(const Object& o, std::size_t objectIndex, JPH::EMotionType motion, const BodyParams* params)
    {
        JPH::Ref<JPH::Shape> shape;
        if (o.shape == SIM_SHAPE_CYLINDER)
        {
            shape = new JPH::CylinderShape(o.extents.y, o.extents.x, params ? params->convexRadius : 0.0f);
        }
        else if (o.shape == SIM_SHAPE_CAPSULE)
        {
            shape = new JPH::CapsuleShape(o.extents.y, o.extents.x);
        }
        else
        {
            const JPH::Vec3 half = toJolt(o.extents);
            // Jolt needs the convex radius to be no more than the smallest half extent; the
            // scene loader checks it, and a mirror without a scene takes the largest that fits.
            const float radius = params ? params->convexRadius : 0.0f;
            shape = new JPH::BoxShape(half, std::min(radius, half.ReduceMin()));
        }
        if (params)
            static_cast<JPH::ConvexShape*>(shape.GetPtr())->SetDensity(params->density);
        const bool isStatic = motion == JPH::EMotionType::Static;
        JPH::BodyCreationSettings settings(shape, JPH::RVec3(toJolt(o.position)), toJolt(o.rotation), motion,
                                           isStatic ? Layers::Static : Layers::Moving);
        if (params)
        {
            settings.mFriction = params->friction;
            settings.mRestitution = params->restitution;
            if (motion == JPH::EMotionType::Dynamic && params->continuous)
                settings.mMotionQuality = JPH::EMotionQuality::LinearCast;
        }
        if (params && params->mass > 0.0f)
        {
            settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            settings.mMassPropertiesOverride.mMass = params->mass;
        }
        if (params && params->damping >= 0.0f)
        {
            settings.mLinearDamping = params->damping;
            settings.mAngularDamping = params->damping;
        }
        if (params)
        {
            settings.mCollisionGroup = params->group;
            settings.mAllowSleeping = params->allowSleeping;
            settings.mAllowDynamicOrKinematic = params->carried;
        }
        settings.mUserData = o.id;
        const JPH::BodyID id = system.GetBodyInterface().CreateAndAddBody(
            settings, isStatic ? JPH::EActivation::DontActivate : JPH::EActivation::Activate);
        // Jolt hands back an invalid id when it is out of bodies. Keeping going would leave an
        // object with no body, so the world faults instead.
        if (id.IsInvalid())
        {
            if (world->fault.empty())
                world->fault = "rigid_bodies: out of body capacity (limits.max_bodies " +
                               std::to_string(system.GetMaxBodies()) + ")";
            return id;
        }
        bodies.push_back({id, objectIndex, motion != JPH::EMotionType::Kinematic});
        return id;
    }

    // `placed` marks a scene prop (not the room shell): moisture finds it through placedIds.
    void addSolid(SimObjectKind kind, Vec3 half, Vec3 position, Quat rotation, bool isStatic, std::uint32_t prop,
                const BodyParams& params, bool placed = false, SimShape shape = SIM_SHAPE_BOX)
    {
        world->objects.add(self, kind, shape, half, isStatic, position, rotation, prop);
        const std::size_t index = world->objects.size() - 1;
        if (placed)
        {
            world->placedIds.push_back(world->objects[index].id);
            world->placedIndices.push_back(index);
        }
        createBody(world->objects[index], index, isStatic ? JPH::EMotionType::Static : JPH::EMotionType::Dynamic,
                   &params);
    }

    // Joins `a` and `b` at `point` (m, world space, as the bodies stand now) so the point stays
    // fixed in both: a ball joint. An invalid `a` means the world. Constraints are added in call
    // order, which is the order they are saved and hashed in.
    void addPointJoint(const JPH::BodyID& a, const JPH::BodyID& b, const Vec3& point)
    {
        JPH::PointConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPoint1 = s.mPoint2 = JPH::RVec3(toJolt(point));
        s.mNumVelocityStepsOverride = kJointVelocitySteps;
        s.mNumPositionStepsOverride = kJointPositionSteps;
        system.AddConstraint(s.Create(bodyForJoint(a), bodyForJoint(b)));
    }

    // As addPointJoint, but the angle between the bodies is limited: the twist axis may swing up to
    // `swing` radians from where it started in any direction and twist by +-`swing` about itself.
    // `twistAxis` and `planeAxis` are perpendicular unit vectors in world space at creation.
    void addSwingTwistJoint(const JPH::BodyID& a, const JPH::BodyID& b, const Vec3& point, const Vec3& twistAxis,
                            const Vec3& planeAxis, float swing)
    {
        JPH::SwingTwistConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPosition1 = s.mPosition2 = JPH::RVec3(toJolt(point));
        s.mTwistAxis1 = s.mTwistAxis2 = toJolt(twistAxis);
        s.mPlaneAxis1 = s.mPlaneAxis2 = toJolt(planeAxis);
        s.mNormalHalfConeAngle = s.mPlaneHalfConeAngle = swing;
        s.mTwistMinAngle = -swing;
        s.mTwistMaxAngle = swing;
        s.mNumVelocityStepsOverride = kJointVelocitySteps;
        s.mNumPositionStepsOverride = kJointPositionSteps;
        system.AddConstraint(s.Create(bodyForJoint(a), bodyForJoint(b)));
    }

    JPH::Body& bodyForJoint(const JPH::BodyID& id)
    {
        if (id.IsInvalid())
            return JPH::Body::sFixedToWorld;
        return *system.GetBodyLockInterfaceNoLock().TryGetBody(id);
    }

    // One hanging chain: links top to bottom, each joined to the one above (the first to the
    // world at the anchor), then the lamp joined to the last. All of them share one collision
    // group in which nothing collides, so a joint's two bodies do not fight their own constraint.
    void buildChain(const scene::Chain& chain, const scene::Scene& scene)
    {
        const std::uint32_t count = chain.links + 1;
        JPH::Ref<JPH::GroupFilterTable> filter = new JPH::GroupFilterTable(count);
        for (std::uint32_t i = 0; i < count; ++i)
            for (std::uint32_t j = i + 1; j < count; ++j)
                filter->DisableCollision(i, j);
        const scene::Material& linkMaterial = scene.materials[chain.linkMaterial];
        const Quat identity;
        const Vec3 half{chain.linkHalfWidth, chain.linkLength * 0.5f, chain.linkHalfWidth};
        JPH::BodyID above; // invalid: the world
        for (std::uint32_t i = 0; i < chain.links; ++i)
        {
            BodyParams params = paramsFor(linkMaterial, 0.0f, false);
            params.mass = chain.linkMass;
            params.damping = chain.damping;
            params.group = JPH::CollisionGroup(filter, 0, i);
            const float jointY = chain.anchor.y - chain.linkLength * static_cast<float>(i);
            const Vec3 centre{chain.anchor.x, jointY - chain.linkLength * 0.5f, chain.anchor.z};
            world->objects.add(self, SIM_OBJECT_CHAIN_LINK, SIM_SHAPE_BOX, half, false, centre, identity, 0);
            const std::size_t index = world->objects.size() - 1;
            const JPH::BodyID body = createBody(world->objects[index], index, JPH::EMotionType::Dynamic, &params);
            if (body.IsInvalid())
                return;
            join(chain.swingTwist, chain.swingLimit, above, body, {chain.anchor.x, jointY, chain.anchor.z});
            above = body;
        }
        const scene::Prop& lamp = scene.props[chain.lamp];
        BodyParams params = paramsFor(scene.materials[lamp.material], lamp.convexRadius, false);
        params.damping = chain.damping;
        params.group = JPH::CollisionGroup(filter, 0, chain.links);
        const float jointY = chain.anchor.y - chain.linkLength * static_cast<float>(chain.links);
        const Vec3 centre{chain.anchor.x, jointY - lamp.half.y, chain.anchor.z};
        world->objects.add(self, lamp.kind, SIM_SHAPE_BOX, lamp.half,
                           false, centre, identity, chain.lamp + 1);
        const std::size_t index = world->objects.size() - 1;
        const JPH::BodyID body = createBody(world->objects[index], index, JPH::EMotionType::Dynamic, &params);
        if (body.IsInvalid())
            return;
        join(chain.swingTwist, chain.swingLimit, above, body, {chain.anchor.x, jointY, chain.anchor.z});
    }

    // One slatted blind: for each slat top to bottom, its two cord links (the one at -along first),
    // each joined at its top to the rail (the world) or to the slat above, then the slat, joined to
    // the bottom of both links. Every body of the blind shares one collision group in which nothing
    // collides, as in a chain.
    void buildBlind(const scene::Blind& blind, const scene::Scene& scene)
    {
        const std::uint32_t count = 3 * blind.slats;
        JPH::Ref<JPH::GroupFilterTable> filter = new JPH::GroupFilterTable(count);
        for (std::uint32_t i = 0; i < count; ++i)
            for (std::uint32_t j = i + 1; j < count; ++j)
                filter->DisableCollision(i, j);
        const scene::Material& linkMaterial = scene.materials[blind.linkMaterial];
        const scene::Prop& slat = scene.props[blind.slat];
        const Vec3 along = blind.alongZ ? Vec3{0.0f, 0.0f, 1.0f} : Vec3{1.0f, 0.0f, 0.0f};
        // The slat's own x turned onto `along`, then tilted about it.
        const JPH::Quat yaw = JPH::Quat::sRotation(JPH::Vec3::sAxisY(), blind.alongZ ? -JPH::JPH_PI * 0.5f : 0.0f);
        const Quat slatRotation = fromJolt(JPH::Quat::sRotation(toJolt(along), blind.tilt) * yaw);
        const Quat identity;
        const Vec3 linkHalf{blind.linkHalfWidth, blind.pitch * 0.5f, blind.linkHalfWidth};
        const float reach = slat.half.x - blind.cordInset;
        const float sides[2] = {-reach, reach};
        JPH::BodyID above[2]; // invalid: the rail, fixed to the world
        std::uint32_t member = 0;
        for (std::uint32_t i = 0; i < blind.slats; ++i)
        {
            const float topY = blind.top.y - blind.pitch * static_cast<float>(i);
            const float slatY = topY - blind.pitch;
            JPH::BodyID cord[2];
            for (int s = 0; s < 2; ++s)
            {
                BodyParams params = paramsFor(linkMaterial, 0.0f, false);
                params.mass = blind.linkMass;
                params.damping = blind.damping;
                params.group = JPH::CollisionGroup(filter, 0, member++);
                const float x = blind.top.x + along.x * sides[s];
                const float z = blind.top.z + along.z * sides[s];
                const Vec3 centre{x, topY - blind.pitch * 0.5f, z};
                world->objects.add(self, SIM_OBJECT_CHAIN_LINK, SIM_SHAPE_BOX, linkHalf, false, centre, identity, 0);
                const std::size_t index = world->objects.size() - 1;
                cord[s] = createBody(world->objects[index], index, JPH::EMotionType::Dynamic, &params);
                if (cord[s].IsInvalid())
                    return;
                join(blind.swingTwist, blind.swingLimit, above[s], cord[s], {x, topY, z});
            }
            BodyParams params = paramsFor(scene.materials[slat.material], slat.convexRadius, slat.continuous);
            params.damping = blind.damping;
            params.group = JPH::CollisionGroup(filter, 0, member++);
            const Vec3 centre{blind.top.x, slatY, blind.top.z};
            world->objects.add(self, slat.kind, SIM_SHAPE_BOX, slat.half, false, centre, slatRotation, blind.slat + 1);
            const std::size_t index = world->objects.size() - 1;
            const JPH::BodyID body = createBody(world->objects[index], index, JPH::EMotionType::Dynamic, &params);
            if (body.IsInvalid())
                return;
            for (int s = 0; s < 2; ++s)
            {
                const Vec3 point{blind.top.x + along.x * sides[s], slatY, blind.top.z + along.z * sides[s]};
                join(blind.swingTwist, blind.swingLimit, cord[s], body, point);
                above[s] = body;
            }
        }
    }

    // One collision group per set of joined placements, with no collisions inside it, so a hinge's
    // bodies never fight their own constraint. Also marks the bodies a motor turns: they must not sleep.
    void jointGroups(const scene::Scene& scene, std::vector<JPH::CollisionGroup>& groups, std::vector<bool>& driven) const
    {
        const std::size_t n = scene.placements.size();
        groups.assign(n, JPH::CollisionGroup());
        driven.assign(n, false);
        if (scene.joints.empty())
            return;
        constexpr std::uint32_t kNone = scene::Joint::kWorld;
        std::vector<std::uint32_t> label(n, kNone);
        for (const scene::Joint& j : scene.joints)
        {
            label[j.b] = j.b;
            if (j.a != scene::Joint::kWorld)
                label[j.a] = j.a;
            if (j.motor)
                driven[j.b] = true;
        }
        // Each joined placement ends with the smallest index of its set as its label.
        for (bool changed = true; changed;)
        {
            changed = false;
            for (const scene::Joint& j : scene.joints)
            {
                if (j.a == scene::Joint::kWorld)
                    continue;
                const std::uint32_t low = std::min(label[j.a], label[j.b]);
                if (label[j.a] != low || label[j.b] != low)
                {
                    label[j.a] = label[j.b] = low;
                    changed = true;
                }
            }
        }
        JPH::CollisionGroup::GroupID next = kJointGroupBase;
        for (std::size_t root = 0; root < n; ++root)
        {
            if (label[root] != root)
                continue;
            std::vector<std::size_t> members;
            for (std::size_t i = root; i < n; ++i)
                if (label[i] == root)
                    members.push_back(i);
            const auto count = static_cast<JPH::uint>(members.size());
            JPH::Ref<JPH::GroupFilterTable> filter = new JPH::GroupFilterTable(count);
            for (JPH::uint i = 0; i < count; ++i)
                for (JPH::uint k = i + 1; k < count; ++k)
                    filter->DisableCollision(i, k);
            for (JPH::uint i = 0; i < count; ++i)
                groups[members[i]] = JPH::CollisionGroup(filter, next, i);
            ++next;
        }
    }

    void buildJoints(const scene::Scene& scene)
    {
        for (const scene::Joint& j : scene.joints)
        {
            const JPH::BodyID a = j.a == scene::Joint::kWorld ? JPH::BodyID() : placedBody(j.a);
            const JPH::BodyID b = placedBody(j.b);
            JPH::HingeConstraintSettings s;
            s.mSpace = JPH::EConstraintSpace::WorldSpace;
            s.mPoint1 = s.mPoint2 = JPH::RVec3(toJolt(j.at));
            s.mHingeAxis1 = s.mHingeAxis2 = toJolt(j.axis);
            s.mNormalAxis1 = s.mNormalAxis2 = toJolt(j.axis).GetNormalizedPerpendicular();
            if (j.limited)
            {
                s.mLimitsMin = j.limitMin;
                s.mLimitsMax = j.limitMax;
            }
            s.mMaxFrictionTorque = j.friction;
            if (j.motor)
                s.mMotorSettings.SetTorqueLimit(j.motor->maxTorque);
            s.mNumVelocityStepsOverride = kJointVelocitySteps;
            s.mNumPositionStepsOverride = kJointPositionSteps;
            HingeRecord record;
            record.constraint = static_cast<JPH::HingeConstraint*>(s.Create(bodyForJoint(a), bodyForJoint(b)));
            system.AddConstraint(record.constraint);
            if (j.motor)
            {
                const scene::Motor& motor = *j.motor;
                Drive drive;
                drive.body = world->objects[world->placedIndices[j.b]].id;
                drive.target = motor.speed;
                drive.on = motor.on ? 1 : 0;
                if (motor.mode == scene::Motor::Mode::Sweep)
                {
                    // The body starts at angle 0; a range that does not hold 0 starts at its nearer end.
                    drive.sweepTarget = std::min(std::max(0.0f, motor.sweepMin), motor.sweepMax);
                    record.constraint->SetMotorState(JPH::EMotorState::Position);
                    record.constraint->SetTargetAngle(drive.sweepTarget);
                }
                else
                {
                    record.constraint->SetTargetAngularVelocity(motor.speed);
                    record.constraint->SetMotorState(motor.on ? JPH::EMotorState::Velocity : JPH::EMotorState::Off);
                }
                record.drive = static_cast<std::int32_t>(world->drives.rows.size());
                record.motor = motor;
                world->drives.rows.push_back(drive);
                driveHinge.push_back(hinges.size());
            }
            hinges.push_back(std::move(record));
        }
    }

    JPH::BodyID placedBody(std::uint32_t placement) const
    {
        const std::size_t index = world->placedIndices[placement];
        for (const BodyRecord& r : bodies)
            if (r.objectIndex == index)
                return r.body;
        return {};
    }

    // The last switch queued for a motor wins. A character may only use a motor's switch, within reach.
    void applyDriveSwitches(const InputQueue& inputs)
    {
        for (const Input& in : inputs.pending())
        {
            if (in.kind != InputKind::DriveSwitch || (in.flags != 0 && in.flags != 1))
                continue;
            const auto id = static_cast<SimObjectId>(in.values[0]);
            const int row = world->drives.find(id);
            if (row < 0)
                continue;
            const HingeRecord& hinge = hinges[driveHinge[static_cast<std::size_t>(row)]];
            if (in.actor != SIM_NO_OBJECT)
            {
                const Object* actor = world->objects.find(in.actor);
                const Object* body = world->objects.find(id);
                if (!actor || actor->kind != SIM_OBJECT_CHARACTER || !body || !(hinge.motor->switchReach > 0.0f) ||
                    length(body->position - actor->position) > hinge.motor->switchReach)
                    continue;
            }
            Drive& drive = world->drives.rows[static_cast<std::size_t>(row)];
            if (drive.on == in.flags)
                continue;
            drive.on = static_cast<std::uint8_t>(in.flags);
            // A sleeping body ignores its motor.
            JPH::BodyInterface& bi = system.GetBodyInterface();
            bi.ActivateBody(hinge.constraint->GetBody2()->GetID());
            if (!hinge.constraint->GetBody1()->IsStatic())
                bi.ActivateBody(hinge.constraint->GetBody1()->GetID());
        }
    }

    void driveMotors()
    {
        for (std::size_t row = 0; row < world->drives.rows.size(); ++row)
        {
            Drive& drive = world->drives.rows[row];
            HingeRecord& hinge = hinges[driveHinge[row]];
            const scene::Motor& motor = *hinge.motor;
            // The power system wrote powerSupply last step (it runs after this system); before its
            // first step, and for a prop it gives nothing, the motor has no power.
            float power = 1.0f;
            if (motor.poweredBy >= 0)
            {
                const std::size_t place = static_cast<std::size_t>(motor.poweredBy);
                const std::int32_t supply = place < world->powerSupply.size() ? world->powerSupply[place] : 0;
                power = supply > 0 ? static_cast<float>(supply) / 65536.0f : 0.0f;
            }
            const bool running = drive.on && power > 0.0f;
            if (motor.mode == scene::Motor::Mode::Speed)
            {
                // An electric motor's torque falls linearly from stall to zero at its free speed, so
                // it eases into speed; past that speed it brakes.
                const float share = drive.target != 0.0f ? std::fabs(1.0f - drive.speed / drive.target) : 1.0f;
                hinge.constraint->GetMotorSettings().SetTorqueLimit(motor.maxTorque * power * std::min(share, 1.0f));
                hinge.constraint->SetMotorState(running ? JPH::EMotorState::Velocity : JPH::EMotorState::Off);
                continue;
            }
            if (!running)
                continue;
            float rate = drive.target;
            if (motor.gearedTo >= 0)
            {
                const HingeRecord& gear = hinges[static_cast<std::size_t>(motor.gearedTo)];
                const Drive& source = world->drives.rows[static_cast<std::size_t>(gear.drive)];
                // A crank turns the sweep the same way whichever way the rotor spins.
                rate *= std::fabs(source.speed / source.target);
            }
            float next = drive.sweepTarget + rate * SIM_STEP_SECONDS * static_cast<float>(drive.sweepDirection);
            if (next >= motor.sweepMax)
            {
                next = motor.sweepMax;
                drive.sweepDirection = -1;
            }
            else if (next <= motor.sweepMin)
            {
                next = motor.sweepMin;
                drive.sweepDirection = 1;
            }
            drive.sweepTarget = next;
            hinge.constraint->SetTargetAngle(next);
        }
    }

    // Body b's angle and speed about the hinge axis, relative to body a.
    void measureDrives()
    {
        for (std::size_t row = 0; row < world->drives.rows.size(); ++row)
        {
            const JPH::HingeConstraint& c = *hinges[driveHinge[row]].constraint;
            const JPH::Body& a = *c.GetBody1();
            const JPH::Body& b = *c.GetBody2();
            const JPH::Vec3 axis = a.GetRotation() * c.GetLocalSpaceHingeAxis1();
            Drive& drive = world->drives.rows[row];
            drive.angle = c.GetCurrentAngle();
            drive.speed = (b.GetAngularVelocity() - a.GetAngularVelocity()).Dot(axis);
        }
    }

    // Joins a hanging body to the one above it (an invalid `above` is the world): a ball joint, or
    // a swing-twist joint hanging straight down and limited to `swingLimit`.
    void join(bool swingTwist, float swingLimit, const JPH::BodyID& above, const JPH::BodyID& below, const Vec3& point)
    {
        if (swingTwist)
            addSwingTwistJoint(above, below, point, {0.0f, -1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, swingLimit);
        else
            addPointJoint(above, below, point);
    }

    JPH::BodyID bodyAt(std::size_t objectIndex) const
    {
        for (const BodyRecord& b : bodies)
            if (b.objectIndex == objectIndex)
                return b.body;
        return {};
    }

    // One power cord: links laid evenly along the path from the appliance point through `via` to
    // the seat, each joined to the one before by a ball joint (the first to the appliance), then the
    // plug over the last stretch, joined to the last link and held in the socket by a fixed seat.
    // The links and the plug share one collision group in which nothing collides, as in a chain.
    void buildCable(const scene::Cable& cable, const scene::Scene& scene, std::size_t number)
    {
        const std::string where = "rigid_bodies: cables[" + std::to_string(number) + "]";
        if (cable.appliance.place >= world->placedIndices.size() || cable.socket.place >= world->placedIndices.size())
        {
            world->fault = where + ": names a placement that has no body";
            return;
        }
        CableRecord record;
        record.applianceIndex = world->placedIndices[cable.appliance.place];
        record.socketIndex = world->placedIndices[cable.socket.place];
        const Object& appliance = world->objects[record.applianceIndex];
        const Object& socket = world->objects[record.socketIndex];
        const Vec3 start = appliance.position + fromJolt(toJolt(appliance.rotation) * toJolt(cable.appliance.at));
        record.seatPoint = socket.position + fromJolt(toJolt(socket.rotation) * toJolt(cable.socket.at));

        std::vector<Vec3> path{start};
        path.insert(path.end(), cable.via.begin(), cable.via.end());
        path.push_back(record.seatPoint);
        float total = 0.0f;
        for (std::size_t i = 1; i < path.size(); ++i)
            total += length(path[i] - path[i - 1]);
        const scene::Prop& plugProp = scene.props[cable.plug];
        const float cordLength = total - 2.0f * plugProp.half.y;
        const float linkLength = cordLength / static_cast<float>(cable.links);
        if (!(cordLength > 0.0f) || !(linkLength > 2.0f * cable.linkHalfWidth))
        {
            world->fault = where + ": the path is too short for its plug and links";
            return;
        }
        // The point `s` metres along the path.
        auto pointAt = [&path](float s) {
            for (std::size_t i = 1; i < path.size(); ++i)
            {
                const Vec3 step = path[i] - path[i - 1];
                const float l = length(step);
                if (s <= l || i + 1 == path.size())
                    return l > 0.0f ? path[i - 1] + step * (std::min(s, l) / l) : path[i - 1];
                s -= l;
            }
            return path.back();
        };
        auto along = [](Vec3 from, Vec3 to) {
            const Vec3 d = to - from;
            const float l = length(d);
            return l > 0.0f ? d * (1.0f / l) : Vec3{0.0f, 1.0f, 0.0f};
        };

        const std::uint32_t count = cable.links + 1;
        JPH::Ref<JPH::GroupFilterTable> filter = new JPH::GroupFilterTable(count);
        for (std::uint32_t i = 0; i < count; ++i)
            for (std::uint32_t j = i + 1; j < count; ++j)
                filter->DisableCollision(i, j);
        const scene::Material& linkMaterial = scene.materials[cable.linkMaterial];
        JPH::BodyID previous = bodyAt(record.applianceIndex);
        record.firstLinkIndex = world->objects.size();
        record.links = cable.links;
        for (std::uint32_t i = 0; i < cable.links; ++i)
        {
            const Vec3 a = pointAt(linkLength * static_cast<float>(i));
            const Vec3 b = pointAt(linkLength * static_cast<float>(i + 1));
            const Quat rotation = fromJolt(JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), toJolt(along(a, b))));
            const Vec3 half{cable.linkHalfWidth, std::max(length(b - a) * 0.5f, cable.linkHalfWidth), cable.linkHalfWidth};
            BodyParams params = paramsFor(linkMaterial, 0.0f, false);
            params.mass = cable.linkMass;
            params.damping = cable.damping;
            params.group = JPH::CollisionGroup(filter, 0, i);
            world->objects.add(self, SIM_OBJECT_CHAIN_LINK, SIM_SHAPE_BOX, half, false, (a + b) * 0.5f, rotation, 0);
            const std::size_t index = world->objects.size() - 1;
            const JPH::BodyID body = createBody(world->objects[index], index, JPH::EMotionType::Dynamic, &params);
            if (body.IsInvalid())
                return;
            addPointJoint(previous, body, a);
            previous = body;
        }

        // The plug lies on the last stretch with its tip at the seat.
        const Vec3 back = pointAt(cordLength);
        const Vec3 dir = along(back, record.seatPoint);
        record.seatedRotation = fromJolt(JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), toJolt(dir)));
        record.seatedPosition = record.seatPoint - dir * plugProp.half.y;
        record.tipLocal = {0.0f, plugProp.half.y, 0.0f};
        BodyParams params = paramsFor(scene.materials[plugProp.material], plugProp.convexRadius, plugProp.continuous);
        params.damping = cable.damping;
        params.group = JPH::CollisionGroup(filter, 0, cable.links);
        params.carried = true;
        world->objects.add(self, plugProp.kind, SIM_SHAPE_BOX, plugProp.half, false, record.seatedPosition,
                           record.seatedRotation, cable.plug + 1);
        record.plugIndex = world->objects.size() - 1;
        record.plug = createBody(world->objects[record.plugIndex], record.plugIndex, JPH::EMotionType::Dynamic, &params);
        if (record.plug.IsInvalid())
            return;
        addPointJoint(previous, record.plug, back);

        // A tether as long as the cord, from the appliance to the plug. The links are a few grams
        // against an appliance of a kilogram or more, and an iterative solver lets a chain with
        // that mass ratio stretch, so the links alone would let a falling appliance reach the floor
        // with the plug still in. The tether carries the pull to the plug, and through it to the
        // seat; the links follow it and give the cord its shape and its collisions.
        JPH::DistanceConstraintSettings tether;
        tether.mSpace = JPH::EConstraintSpace::WorldSpace;
        tether.mPoint1 = JPH::RVec3(toJolt(start));
        tether.mPoint2 = JPH::RVec3(toJolt(back));
        tether.mMinDistance = 0.0f;
        tether.mMaxDistance = cordLength;
        tether.mNumVelocityStepsOverride = kJointVelocitySteps;
        tether.mNumPositionStepsOverride = kJointPositionSteps;
        system.AddConstraint(tether.Create(bodyForJoint(bodyAt(record.applianceIndex)), bodyForJoint(record.plug)));

        JPH::FixedConstraintSettings s;
        s.mSpace = JPH::EConstraintSpace::WorldSpace;
        s.mPoint1 = s.mPoint2 = JPH::RVec3(toJolt(record.seatPoint));
        s.mNumVelocityStepsOverride = kJointVelocitySteps;
        s.mNumPositionStepsOverride = kJointPositionSteps;
        record.seat = static_cast<JPH::FixedConstraint*>(
            s.Create(bodyForJoint(bodyAt(record.socketIndex)), bodyForJoint(record.plug)));
        system.AddConstraint(record.seat);
        record.breakImpulse = cable.breakForceN * SIM_STEP_SECONDS;
        record.reachM = cable.reachM;
        record.seatM = cable.seatM;
        record.seatSpeed = cable.seatSpeed;
        cables.push_back(record);
        world->plugSeated.push_back(kPlugSeated);
    }

    int cableOfPlug(SimObjectId plug) const
    {
        for (std::size_t i = 0; i < cables.size(); ++i)
            if (world->objects[cables[i].plugIndex].id == plug)
                return static_cast<int>(i);
        return -1;
    }

    void pullPlug(std::size_t i)
    {
        CableRecord& c = cables[i];
        c.seat->SetEnabled(false);
        JPH::BodyInterface& bi = system.GetBodyInterface();
        if (world->plugSeated[i] == kPlugSeating)
        {
            // Let go on the way in: it falls from where the hand had it, at rest.
            bi.SetMotionType(c.plug, JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
            bi.SetLinearAndAngularVelocity(c.plug, JPH::Vec3::sZero(), JPH::Vec3::sZero());
        }
        world->plugSeated[i] = kPlugOut;
        bi.ActivateBody(c.plug);
    }

    // Plugs pulled and seated by characters, in the order queued. Pulling is at once; seating starts
    // carrying the plug to the socket (carryPlugs), so the cord follows it.
    void applyPlugs(const InputQueue& inputs)
    {
        for (const Input& in : inputs.pending())
        {
            if (in.kind != InputKind::PlugSeat)
                continue;
            const Object* actor = world->objects.find(in.actor);
            const int i = cableOfPlug(static_cast<SimObjectId>(in.values[0]));
            if (!actor || actor->kind != SIM_OBJECT_CHARACTER || i < 0 || in.flags > 1)
                continue;
            CableRecord& c = cables[static_cast<std::size_t>(i)];
            const Object& plug = world->objects[c.plugIndex];
            const std::size_t at = static_cast<std::size_t>(i);
            if (length(plug.position - actor->position) > c.reachM)
                continue;
            if (in.flags == 0)
            {
                // Out, or stop carrying it in.
                if (world->plugSeated[at] != kPlugOut)
                    pullPlug(at);
                continue;
            }
            if (world->plugSeated[at] != kPlugOut)
                continue;
            const Vec3 tip = plug.position + fromJolt(toJolt(plug.rotation) * toJolt(c.tipLocal));
            if (length(tip - c.seatPoint) > c.seatM)
                continue;
            // Held, the plug is moved and not pushed: kinematic until it is in.
            world->plugSeated[at] = kPlugSeating;
            system.GetBodyInterface().SetMotionType(c.plug, JPH::EMotionType::Kinematic, JPH::EActivation::Activate);
        }
    }

    // Each plug being seated is a kinematic body moved toward its seated pose at seat_speed,
    // turning to match on the way, so the links (and, through the tether, the appliance) follow it
    // as they would a hand. Within one step's travel it is set on the pose the seat was made with,
    // made dynamic again and the seat enabled, so the joint starts with no error.
    void carryPlugs()
    {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (std::size_t i = 0; i < cables.size(); ++i)
        {
            if (world->plugSeated[i] != kPlugSeating)
                continue;
            CableRecord& c = cables[i];
            JPH::RVec3 position;
            JPH::Quat rotation;
            bi.GetPositionAndRotation(c.plug, position, rotation);
            const JPH::Vec3 delta = toJolt(c.seatedPosition) - JPH::Vec3(position);
            const float distance = delta.Length();
            const float travel = c.seatSpeed * SIM_STEP_SECONDS;
            if (distance <= travel)
            {
                bi.SetMotionType(c.plug, JPH::EMotionType::Dynamic, JPH::EActivation::Activate);
                bi.SetPositionAndRotation(c.plug, JPH::RVec3(toJolt(c.seatedPosition)), toJolt(c.seatedRotation),
                                          JPH::EActivation::Activate);
                bi.SetLinearAndAngularVelocity(c.plug, JPH::Vec3::sZero(), JPH::Vec3::sZero());
                c.seat->SetEnabled(true);
                world->plugSeated[i] = kPlugSeated;
                continue;
            }
            // One step's travel along the line, and the same share of the turn still to make.
            const float share = travel / distance;
            const JPH::Quat target = rotation.SLERP(toJolt(c.seatedRotation), share).Normalized();
            bi.MoveKinematic(c.plug, position + JPH::RVec3(delta * share), target, SIM_STEP_SECONDS);
        }
    }

    // A seat whose pull over the last step passed the cable's limit lets the plug go.
    void breakSeats()
    {
        for (std::size_t i = 0; i < cables.size(); ++i)
        {
            const CableRecord& c = cables[i];
            if (world->plugSeated[i] != kPlugSeated)
                continue;
            const JPH::Vec3 pull = c.seat->GetTotalLambdaPosition();
            if (pull.LengthSq() > c.breakImpulse * c.breakImpulse)
                pullPlug(i);
        }
    }

    JPH::BodyID bodyOf(SimObjectId object) const
    {
        if (object == SIM_NO_OBJECT)
            return {};
        for (const BodyRecord& b : bodies)
            if ((*world).objects[b.objectIndex].id == object)
                return b.body;
        return {};
    }

    struct Panel
    {
        JPH::BodyID body;
        SimObjectId object;
        Vec3 top;
        float drag;
    };
    std::vector<Panel> panels;

    bool buildCurtain(const scene::Curtain& c)
    {
        using Mesh = JPH::SoftBodySharedSettings;
        JPH::Ref<Mesh> mesh = new Mesh;
        const float invMass = float(SIM_NET_COLS * SIM_NET_ROWS) / (c.density * c.width * c.drop);
        for (unsigned row = 0; row < SIM_NET_ROWS; ++row)
        {
            for (unsigned col = 0; col < SIM_NET_COLS; ++col)
            {
                const float y = -c.drop * float(row) / (SIM_NET_ROWS - 1);
                const float z = c.width * (float(col) / (SIM_NET_COLS - 1) - 0.5f);
                const float x = col % 2 == 0 ? c.fold : -c.fold;
                mesh->mVertices.emplace_back(JPH::Float3(x, y, z), JPH::Float3(0, 0, 0), row ? invMass : 0.0f);
                if (row && col)
                {
                    const unsigned i = row * SIM_NET_COLS + col;
                    mesh->AddFace(Mesh::Face(i - SIM_NET_COLS - 1, i - 1, i));
                    mesh->AddFace(Mesh::Face(i - SIM_NET_COLS - 1, i, i - SIM_NET_COLS));
                }
            }
        }
        const Mesh::VertexAttributes cloth(0.0f, c.shear, c.bend);
        mesh->CreateConstraints(&cloth, 1);
        mesh->Optimize();
        JPH::SoftBodyCreationSettings settings;
        settings.mSettings = mesh;
        settings.mPosition = JPH::RVec3(toJolt(c.top));
        settings.mObjectLayer = Layers::Moving;
        settings.mFacesDoubleSided = true;
        settings.mUpdatePosition = false;
        settings.mLinearDamping = c.damping;
        settings.mVertexRadius = 0.003f;
        settings.mMaxLinearVelocity = 8.0f;
        const auto index = world->objects.size();
        const auto object = world->objects.add(self, SIM_OBJECT_CURTAIN, SIM_SHAPE_SHEET,
                                               {c.fold, c.drop * 0.5f, c.width * 0.5f}, false, c.top, {});
        settings.mUserData = object;
        const auto id = system.GetBodyInterface().CreateAndAddSoftBody(settings, JPH::EActivation::Activate);
        if (id.IsInvalid())
        {
            world->fault = "rigid_bodies: no body available for curtain";
            return false;
        }
        bodies.push_back({id, index, true});
        panels.push_back({id, object, c.top, c.drag});
        return true;
    }

    // Physics runs before air, so these samples are from the last completed tick.
    void blowCurtains()
    {
        const auto& air = world->air;
        if (air.jets.empty() && air.wakes.empty())
            return;
        for (const Panel& panel : panels)
        {
            if (panel.drag == 0)
                continue;
            JPH::BodyLockWrite lock(system.GetBodyLockInterfaceNoLock(), panel.body);
            if (!lock.Succeeded())
                continue;
            auto& vertices = static_cast<JPH::SoftBodyMotionProperties*>(lock.GetBody().GetMotionProperties())->GetVertices();
            bool wake = false;
            for (unsigned i = SIM_NET_COLS; i < vertices.size(); ++i)
            {
                auto& v = vertices[i];
                const Vec3 wind = air.sample(panel.top + fromJolt(v.mPosition));
                if (dot(wind, wind) < 0.0001f)
                    continue;
                v.mVelocity += (toJolt(wind) - v.mVelocity) * (panel.drag * SIM_STEP_SECONDS);
                wake = true;
            }
            if (wake)
                system.GetBodyInterfaceNoLock().ActivateBody(panel.body);
        }
    }

    // Remember the material point selected on press, even when the hem swings past the ray.
    int nearestFreeVertex(JPH::BodyID id, Vec3 point) const
    {
        JPH::BodyLockRead lock(system.GetBodyLockInterfaceNoLock(), id);
        if (!lock.Succeeded())
            return -1;
        const auto& v = static_cast<const JPH::SoftBodyMotionProperties*>(lock.GetBody().GetMotionProperties())->GetVertices();
        int best = -1;
        float distance = 1.0f;
        for (unsigned i = SIM_NET_COLS; i < v.size(); ++i)
        {
            const float d = (toJolt(point) - v[i].mPosition).LengthSq();
            if (d < distance)
            {
                best = static_cast<int>(i);
                distance = d;
            }
        }
        return best;
    }

    void pullCurtain(JPH::BodyID id, int vertex, Vec3 localTarget)
    {
        JPH::BodyLockWrite lock(system.GetBodyLockInterfaceNoLock(), id);
        if (!lock.Succeeded())
            return;
        auto& v = static_cast<JPH::SoftBodyMotionProperties*>(lock.GetBody().GetMotionProperties())->GetVertices()[vertex];
        const Vec3 delta = localTarget - fromJolt(v.mPosition);
        v.mVelocity = toJolt(delta * (6.0f / std::max(0.25f, length(delta))));
        system.GetBodyInterfaceNoLock().ActivateBody(id);
    }

    void applyGrips(const InputQueue& inputs)
    {
        const auto& pending = inputs.pending();
        // Dropping, losing focus or leaving the session all stop the hold stream.
        std::erase_if(grips, [&](const Grip& grip) {
            return std::none_of(pending.begin(), pending.end(), [&](const Input& in) {
                return in.kind == InputKind::Grip && in.actor == grip.actor && in.flags != SIM_GRIP_BEGIN;
            });
        });
        auto& bi = system.GetBodyInterface();
        for (const Input& in : pending)
        {
            if (in.kind != InputKind::Grip)
                continue;
            const Object* actor = world->objects.find(in.actor);
            if (!actor)
                continue;
            const Vec3 eye = actor->position + Vec3{0, SIM_CHARACTER_EYE_HEIGHT - SIM_CHARACTER_HEIGHT * 0.5f, 0};
            const Vec3 aim{in.values[0], in.values[1], in.values[2]};
            if (in.flags == SIM_GRIP_BEGIN)
            {
                QueryHit hit{};
                if (!world->collision->raycast(eye, aim * 2.5f, in.actor, hit))
                    continue;
                const Object* target = world->objects.find(hit.object);
                if (!target || (target->kind != SIM_OBJECT_PROP && target->kind != SIM_OBJECT_CURTAIN) ||
                    target->isStatic || cableOfPlug(hit.object) >= 0)
                    continue;
                if (std::any_of(grips.begin(), grips.end(), [&](const Grip& g) { return g.object == hit.object; }))
                    continue;
                int vertex = -1;
                if (target->kind == SIM_OBJECT_CURTAIN)
                {
                    vertex = nearestFreeVertex(bodyOf(hit.object), hit.position - target->position);
                    if (vertex < 0)
                        continue;
                }
                grips.push_back({in.actor, hit.object, 0, vertex});
            }
            auto grip = std::find_if(grips.begin(), grips.end(), [&](const Grip& g) { return g.actor == in.actor; });
            if (grip == grips.end())
                continue;
            const Object* target = world->objects.find(grip->object);
            const JPH::BodyID id = bodyOf(grip->object);
            if (!target || id.IsInvalid() || length(target->position - eye) > 3.0f)
            {
                grips.erase(grip);
                continue;
            }
            if (grip->vertex >= 0)
            {
                if (in.flags == SIM_GRIP_THROW)
                    grips.erase(grip);
                else
                    pullCurtain(id, grip->vertex, eye + aim * 0.78f - target->position);
                continue;
            }
            constexpr std::uint32_t kFullCharge = 60;
            if (in.flags == SIM_GRIP_THROW)
            {
                const float speed = 4.0f + 8.0f * static_cast<float>(grip->charge) / kFullCharge;
                bi.SetLinearVelocity(id, toJolt(aim * speed));
                grips.erase(grip);
                continue;
            }
            if (in.flags == SIM_GRIP_CHARGE && grip->charge < kFullCharge)
                ++grip->charge;
            // Keep contact resolution in Jolt. Limit the correction so turning cannot teleport a body.
            const Vec3 delta = eye + aim * 0.78f - target->position;
            const float scale = 6.0f / std::max(0.25f, length(delta));
            bi.SetLinearVelocity(id, toJolt(delta * scale));
        }
    }

    void applyShakes(const InputQueue& inputs)
    {
        float strength = 0.0f;
        for (const Input& in : inputs.pending())
            if (in.kind == InputKind::Shake)
                strength += in.values[0];
        if (strength == 0.0f)
            return;
        JPH::BodyInterface& bi = system.GetBodyInterface();
        int n = 0;
        for (const BodyRecord& b : bodies)
        {
            if (!b.owned || world->objects[b.objectIndex].isStatic || world->objects[b.objectIndex].kind == SIM_OBJECT_CURTAIN)
                continue;
            // A fixed spread of directions, chosen by body index, so the input is reproducible.
            const float side = (n % 2 == 0) ? 1.0f : -1.0f;
            const JPH::Vec3 dir(0.3f * side, 1.0f, 0.2f * static_cast<float>(n % 3 - 1));
            bi.AddLinearVelocity(b.body, dir * strength);
            ++n;
        }
    }

    // Each push brings the object's speed along the push direction up to the pusher's, scaled down
    // when the object outweighs the pusher. Applied at the contact point, so an off-centre push
    // turns the object too.
    void applyPushes(const PushQueue& pushes)
    {
        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (const Push& p : pushes.pending())
        {
            const BodyRecord* record = nullptr;
            for (const BodyRecord& b : bodies)
                if (b.owned && world->objects[b.objectIndex].id == p.object)
                    record = &b;
            if (!record || world->objects[record->objectIndex].kind == SIM_OBJECT_CURTAIN ||
                bi.GetMotionType(record->body) != JPH::EMotionType::Dynamic)
                continue;
            float inverseMass = 0.0f;
            {
                JPH::BodyLockRead lock(system.GetBodyLockInterfaceNoLock(), record->body);
                if (!lock.Succeeded())
                    continue;
                inverseMass = lock.GetBody().GetMotionProperties()->GetInverseMass();
            }
            if (inverseMass <= 0.0f)
                continue;
            const float mass = 1.0f / inverseMass;
            const JPH::Vec3 dir = toJolt(p.direction);
            const float along = bi.GetLinearVelocity(record->body).Dot(dir);
            if (along >= p.speed)
                continue;
            const float share = std::min(1.0f, p.pusherMass * inverseMass);
            const float deltaV = (p.speed - along) * share;
            bi.AddImpulse(record->body, dir * (deltaV * mass), JPH::RVec3(toJolt(p.point)));
        }
    }

    // New objects owned by other systems get a kinematic body; existing mirrors move to where
    // their owner put them during this step.
    void followForeignObjects(float dt)
    {
        const ObjectTable& objects = world->objects;
        for (; objectsSeen < objects.size(); ++objectsSeen)
            if (objects[objectsSeen].owner != self)
                createBody(objects[objectsSeen], objectsSeen, JPH::EMotionType::Kinematic, foreign ? &*foreign : nullptr);

        JPH::BodyInterface& bi = system.GetBodyInterface();
        for (const BodyRecord& b : bodies)
        {
            if (b.owned)
                continue;
            const Object& o = objects[b.objectIndex];
            bi.MoveKinematic(b.body, JPH::RVec3(toJolt(o.position)), toJolt(o.rotation), dt);
        }
    }

    void publishPoses()
    {
        const JPH::BodyInterface& bi = system.GetBodyInterfaceNoLock();
        for (const BodyRecord& b : bodies)
        {
            if (!b.owned)
                continue;
            JPH::RVec3 p;
            JPH::Quat q;
            bi.GetPositionAndRotation(b.body, p, q);
            world->objects.setPose(self, b.objectIndex, fromJolt(JPH::Vec3(p)), fromJolt(q));
        }
    }

    static BodyParams paramsFor(const scene::Material& m, float convexRadius, bool continuous)
    {
        BodyParams p{m.density, m.friction, m.restitution, convexRadius, continuous, 0.0f, -1.0f, JPH::CollisionGroup(), true};
        return p;
    }

    // Creates the scene's objects: the shell, then each placement in order. Every number comes
    // from the scene; the box dimensions of the shell follow from the grid.
    bool buildScene(const scene::Scene& scene)
    {
        const Quat identity;
        if (scene.shell)
        {
            const scene::Material& material = scene.materials[scene.shell->material];
            const BodyParams params = paramsFor(material, scene.shell->convexRadius, false);
            const float cell = scene.cellSize;
            const float width = static_cast<float>(scene.cellsX) * cell;
            const float height = static_cast<float>(scene.cellsY) * cell;
            const float depth = static_cast<float>(scene.cellsZ) * cell;
            const float wall = scene.shell->thickness;
            const float hw = width * 0.5f;
            const float hh = height * 0.5f;
            const float hd = depth * 0.5f;
            // Floor, ceiling, left, right, back, front.
            addSolid(SIM_OBJECT_ROOM, {hw + wall, wall, hd + wall}, {hw, -wall, hd}, identity, true, 0, params);
            addSolid(SIM_OBJECT_ROOM, {hw + wall, wall, hd + wall}, {hw, height + wall, hd}, identity, true, 0, params);
            addSolid(SIM_OBJECT_ROOM, {wall, hh, hd}, {-wall, hh, hd}, identity, true, 0, params);
            addSolid(SIM_OBJECT_ROOM, {wall, hh, hd}, {width + wall, hh, hd}, identity, true, 0, params);
            addSolid(SIM_OBJECT_ROOM, {hw, hh, wall}, {hw, hh, -wall}, identity, true, 0, params);
            addSolid(SIM_OBJECT_ROOM, {hw, hh, wall}, {hw, hh, depth + wall}, identity, true, 0, params);
        }
        std::vector<JPH::CollisionGroup> groups;
        std::vector<bool> driven;
        jointGroups(scene, groups, driven);
        for (std::size_t p = 0; p < scene.placements.size(); ++p)
        {
            const scene::Placement& placement = scene.placements[p];
            const scene::Prop& prop = scene.props[placement.prop];
            BodyParams params = paramsFor(scene.materials[prop.material], prop.convexRadius, prop.continuous);
            params.group = groups[p];
            params.allowSleeping = !driven[p];
            const Quat rotation =
                fromJolt(JPH::Quat::sRotation(JPH::Vec3(placement.axis.x, placement.axis.y, placement.axis.z), placement.radians));
            addSolid(prop.kind, prop.half, placement.at, rotation, prop.isStatic, placement.prop + 1, params, true, prop.shape);
            if (!world->fault.empty())
                return false;
        }
        for (const scene::Chain& chain : scene.chains)
        {
            buildChain(chain, scene);
            if (!world->fault.empty())
                return false;
        }
        for (const scene::Blind& blind : scene.blinds)
        {
            buildBlind(blind, scene);
            if (!world->fault.empty())
                return false;
        }
        buildJoints(scene);
        for (std::size_t i = 0; i < scene.cables.size(); ++i)
        {
            buildCable(scene.cables[i], scene, i);
            if (!world->fault.empty())
                return false;
        }
        for (const auto& panel : scene.curtains)
            if (!buildCurtain(panel))
                return false;
        system.OptimizeBroadPhase();
        return world->fault.empty();
    }

    // Normal at a point on a body, pointing out of it.
    Vec3 surfaceNormal(const JPH::BodyID& id, const JPH::SubShapeID& subShape, JPH::RVec3Arg point) const
    {
        JPH::BodyLockRead lock(system.GetBodyLockInterfaceNoLock(), id);
        if (!lock.Succeeded())
            return {};
        return fromJolt(lock.GetBody().GetWorldSpaceSurfaceNormal(subShape, point));
    }

    SimObjectId objectIdOf(const JPH::BodyID& id) const
    {
        return static_cast<SimObjectId>(system.GetBodyInterfaceNoLock().GetUserData(id));
    }
};

RigidBodiesSystem::RigidBodiesSystem(SystemContext& context)
{
    ensureJoltRegistered();
    const Scene* waterScene = context.world.scene.get();
    m = std::make_unique<Impl>(waterScene ? waterScene->maxBodies : 1024);
    m->self = context.id;
    m->world = &context.world;
    m->system.SetGravity(JPH::Vec3(context.desc.gravity[0], context.desc.gravity[1], context.desc.gravity[2]));
    if (context.scene)
    {
        const scene::Scene& scene = *context.scene;
        const scene::Material& material = scene.materials[scene.foreignMaterial];
        m->foreign = Impl::paramsFor(material, 0.0f, false);
        // Preflight: a scene that needs more bodies than it allows never gets a world.
        if (scene.objectCount() > static_cast<std::size_t>(waterScene ? waterScene->maxBodies : 1024))
            return;
        m->ready = m->buildScene(scene);
    }
    else
    {
        m->ready = true; // a bare grid has no room to build
    }
    m->objectsSeen = context.world.objects.size();
    context.world.collision = this;
}

RigidBodiesSystem::~RigidBodiesSystem()
{
    if (m->world && m->world->collision == this)
        m->world->collision = nullptr;
    JPH::Constraints constraints = m->system.GetConstraints();
    if (!constraints.empty())
    {
        std::vector<JPH::Constraint*> raw;
        raw.reserve(constraints.size());
        for (const JPH::Ref<JPH::Constraint>& c : constraints)
            raw.push_back(c.GetPtr());
        m->system.RemoveConstraints(raw.data(), static_cast<int>(raw.size()));
    }
    JPH::BodyInterface& bi = m->system.GetBodyInterface();
    for (const BodyRecord& b : m->bodies)
    {
        bi.RemoveBody(b.body);
        bi.DestroyBody(b.body);
    }
}

void RigidBodiesSystem::step(WorldState& world)
{
    m->applyShakes(world.inputs);
    m->applyDriveSwitches(world.inputs);
    m->followForeignObjects(SIM_STEP_SECONDS);
    m->applyPushes(world.pushes);
    m->applyPlugs(world.inputs);
    m->carryPlugs();
    if (!world.fault.empty())
        return;
    m->blowCurtains();
    m->applyGrips(world.inputs);
    m->driveMotors();
    const JPH::EPhysicsUpdateError error = m->system.Update(SIM_STEP_SECONDS, 1, &m->tempAllocator, &m->jobs);
    if (error != JPH::EPhysicsUpdateError::None)
    {
        world.fault = "rigid_bodies: physics update failed (error flags " +
                      std::to_string(static_cast<unsigned>(error)) + ")";
        return;
    }
    m->measureDrives();
    m->breakSeats();
    m->publishPoses();
}

bool RigidBodiesSystem::ready() const
{
    return m->ready;
}

bool RigidBodiesSystem::curtain(int32_t index, SimCurtain& out) const
{
    if (index < 0 || static_cast<std::size_t>(index) >= m->panels.size())
        return false;
    const auto& panel = m->panels[index];
    JPH::BodyLockRead lock(m->system.GetBodyLockInterfaceNoLock(), panel.body);
    if (!lock.Succeeded())
        return false;
    const auto& body = lock.GetBody();
    out.object = panel.object;
    out.awake = body.IsActive() ? 1 : 0;
    const auto& v = static_cast<const JPH::SoftBodyMotionProperties*>(body.GetMotionProperties())->GetVertices();
    for (unsigned i = 0; i < v.size(); ++i)
    {
        const Vec3 p = panel.top + fromJolt(v[i].mPosition);
        out.points[i][0] = p.x;
        out.points[i][1] = p.y;
        out.points[i][2] = p.z;
    }
    return true;
}

int32_t RigidBodiesSystem::cableCount() const
{
    return static_cast<int32_t>(m->cables.size());
}

bool RigidBodiesSystem::cable(int32_t index, SimCable& out) const
{
    if (index < 0 || static_cast<std::size_t>(index) >= m->cables.size())
        return false;
    const CableRecord& c = m->cables[static_cast<std::size_t>(index)];
    const ObjectTable& objects = m->world->objects;
    out.appliance = objects[c.applianceIndex].id;
    out.socket = objects[c.socketIndex].id;
    out.plug = objects[c.plugIndex].id;
    out.first_link = objects[c.firstLinkIndex].id;
    out.links = static_cast<int32_t>(c.links);
    out.seated = m->world->plugSeated[static_cast<std::size_t>(index)];
    out.seating = out.seated == kPlugSeating ? 1 : 0;
    out.seated = out.seated == kPlugSeated ? 1 : 0;
    return true;
}

bool RigidBodiesSystem::isPlug(SimObjectId plug) const
{
    return m->cableOfPlug(plug) >= 0;
}

bool RigidBodiesSystem::restoreFrom(const System& source)
{
    const auto& original = *static_cast<const RigidBodiesSystem&>(source).m;
    // Jolt restores motion and contact state into matching body IDs. Recreate only mirrors
    // already present at the checkpoint. Newly queued characters wait for the next step.
    for (std::size_t i = m->bodies.size(); i < original.bodies.size(); ++i)
    {
        const auto& record = original.bodies[i];
        if (record.owned)
            return false;
        m->createBody(m->world->objects[record.objectIndex], record.objectIndex, JPH::EMotionType::Kinematic,
                      m->foreign ? &*m->foreign : nullptr);
        if (m->bodies.size() != i + 1 || m->bodies.back().body != record.body)
            return false;
    }
    m->grips = original.grips;
    m->objectsSeen = original.objectsSeen;
    // Jolt's state does not hold a body's motion type: a plug being carried is kinematic. Set
    // before the restore, so the restored velocities and sleep state are the ones kept.
    if (m->cables.size() != original.cables.size() || original.world->plugSeated.size() != m->cables.size())
        return false;
    for (std::size_t i = 0; i < m->cables.size(); ++i)
        if (original.world->plugSeated[i] == kPlugSeating)
            m->system.GetBodyInterface().SetMotionType(m->cables[i].plug, JPH::EMotionType::Kinematic,
                                                       JPH::EActivation::DontActivate);
    JPH::StateRecorderImpl recorder;
    original.system.SaveState(recorder);
    recorder.Rewind();
    return m->system.RestoreState(recorder) && !recorder.IsFailed();
}

void RigidBodiesSystem::hashState(Hasher& hasher) const
{
    // Jolt's own snapshot: positions, rotations, velocities, sleep state and the contact cache.
    // Transforms alone would hash two worlds equal that step differently.
    HashRecorder recorder(hasher);
    m->system.SaveState(recorder);
    hasher.value(static_cast<std::uint64_t>(m->objectsSeen));
    if (!m->grips.empty())
    {
        hasher.value(static_cast<std::uint64_t>(m->grips.size()));
        for (const auto& grip : m->grips)
        {
            hasher.value(grip.actor);
            hasher.value(grip.object);
            hasher.value(grip.charge);
            if (grip.vertex >= 0)
                hasher.value(grip.vertex);
        }
    }
    if (!m->panels.empty())
    {
        const auto& air = m->world->air;
        hasher.value(static_cast<std::uint64_t>(air.jets.size()));
        for (const auto& jet : air.jets)
        {
            hasher.value(jet.hub);
            hasher.value(jet.axis);
            hasher.value(jet.speed);
        }
        hasher.value(static_cast<std::uint64_t>(air.wakes.size()));
        for (const auto& wake : air.wakes)
        {
            hasher.value(wake.start);
            hasher.value(wake.motion);
            hasher.value(wake.half);
            hasher.value(wake.inverseLengthSquared);
        }
    }
    // Only a world with motors hashes them, so one without keeps the hash it had before motors.
    if (!m->world->drives.rows.empty())
        m->world->drives.hashState(hasher);
    // Jolt's state already holds each seat's enabled flag; the world's copy is hashed too, so a
    // clone that copied one and not the other cannot hash equal. A world without cables hashes
    // what it did before cables existed.
    for (std::uint8_t seated : m->world->plugSeated)
        hasher.value(seated);
}

bool RigidBodiesSystem::raycast(const Vec3& origin, const Vec3& displacement, SimObjectId ignore, QueryHit& out) const
{
    const JPH::RRayCast ray{JPH::RVec3(toJolt(origin)), toJolt(displacement)};
    JPH::RayCastResult result;
    const JPH::IgnoreSingleBodyFilter filter(m->bodyOf(ignore));
    if (!m->system.GetNarrowPhaseQuery().CastRay(ray, result, {}, {}, filter))
        return false;
    const JPH::RVec3 point = ray.GetPointOnRay(result.mFraction);
    out.object = m->objectIdOf(result.mBodyID);
    out.fraction = result.mFraction;
    out.position = fromJolt(JPH::Vec3(point));
    out.normal = m->surfaceNormal(result.mBodyID, result.mSubShapeID2, point);
    return true;
}

bool RigidBodiesSystem::castCapsule(const Vec3& centre, float radius, float halfHeight, const Vec3& displacement,
                                    SimObjectId ignore, QueryHit& out) const
{
    if (!(radius > 0.0f) || !(halfHeight > 0.0f) || dot(displacement, displacement) == 0.0f)
        return false;
    const JPH::Ref<JPH::Shape> shape = new JPH::CapsuleShape(halfHeight, radius);
    const JPH::RShapeCast cast = JPH::RShapeCast::sFromWorldTransform(
        shape, JPH::Vec3::sOne(), JPH::RMat44::sTranslation(JPH::RVec3(toJolt(centre))), toJolt(displacement));
    JPH::ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    JPH::AllHitCollisionCollector<JPH::CastShapeCollector> collector;
    const JPH::IgnoreSingleBodyFilter filter(m->bodyOf(ignore));
    m->system.GetNarrowPhaseQuery().CastShape(cast, settings, JPH::RVec3::sZero(), collector, {}, {}, filter);

    // Collection order is an implementation detail of the broad phase; choose by a total order
    // (fraction, then object id) so the answer does not depend on it.
    bool found = false;
    for (const JPH::ShapeCastResult& hit : collector.mHits)
    {
        const JPH::Vec3 axis = hit.mPenetrationAxis;
        if (axis.LengthSq() == 0.0f)
            continue;
        const Vec3 normal = fromJolt(-axis.Normalized());
        if (dot(normal, displacement) >= 0.0f)
            continue; // moving away from this contact
        const SimObjectId id = m->objectIdOf(hit.mBodyID2);
        if (found && (hit.mFraction > out.fraction || (hit.mFraction == out.fraction && id >= out.object)))
            continue;
        found = true;
        out.object = id;
        out.fraction = hit.mFraction;
        out.position = fromJolt(hit.mContactPointOn2);
        out.normal = normal;
    }
    return found;
}

std::unique_ptr<System> createSystem_rigid_bodies(SystemContext& context)
{
    auto system = std::make_unique<RigidBodiesSystem>(context);
    if (!system->ready())
        return nullptr;
    return system;
}
} // namespace sim

extern "C" int32_t sim_world_curtain(const SimWorld* world, int32_t index, SimCurtain* out)
{
    const auto* system = sim::findSystem<sim::RigidBodiesSystem>(world);
    return system && out && system->curtain(index, *out) ? 1 : 0;
}

extern "C" int32_t sim_world_input_grip(SimWorld* world, SimObjectId actor, const float aim[3], int32_t command)
{
    if (!sim::findWritableSystem<sim::RigidBodiesSystem>(world) || !aim ||
        command < SIM_GRIP_BEGIN || command > SIM_GRIP_THROW)
        return 0;
    const auto* who = world->state.objects.find(actor);
    const sim::Vec3 direction{aim[0], aim[1], aim[2]};
    if (!who || who->kind != SIM_OBJECT_CHARACTER || !sim::isFinite(direction) ||
        std::abs(sim::dot(direction, direction) - 1.0f) > 0.001f)
        return 0;
    for (const auto& queued : world->state.inputs.pending())
        if (queued.kind == sim::InputKind::Grip && queued.actor == actor)
            return 0;
    sim::Input in;
    in.actor = actor;
    in.kind = sim::InputKind::Grip;
    in.flags = static_cast<std::uint32_t>(command);
    std::copy_n(aim, 3, in.values);
    world->state.inputs.push(in);
    return 1;
}

extern "C" int32_t sim_world_input_shake(SimWorld* world, SimObjectId actor, float strength)
{
    if (!sim::findWritableSystem<sim::RigidBodiesSystem>(world))
        return 0;
    if (!std::isfinite(strength) || strength < 0.0f || strength > SIM_SHAKE_MAX_STRENGTH)
        return 0;
    if (actor != SIM_NO_OBJECT && !world->state.objects.find(actor))
        return 0;
    // Match the summation order in applyShakes, including inputs from other actors.
    float queued = 0.0f;
    for (const auto& input : world->state.inputs.pending())
        if (input.kind == sim::InputKind::Shake)
            queued += input.values[0];
    if (strength > SIM_SHAKE_MAX_STRENGTH - queued)
        return 0;
    sim::Input in;
    in.actor = actor;
    in.kind = sim::InputKind::Shake;
    in.values[0] = strength;
    world->state.inputs.push(in);
    return 1;
}

namespace sim
{
float RigidBodiesSystem::switchReach(int row) const
{
    if (row < 0 || static_cast<std::size_t>(row) >= m->driveHinge.size())
        return 0.0f;
    return m->hinges[m->driveHinge[static_cast<std::size_t>(row)]].motor->switchReach;
}
} // namespace sim

extern "C" int32_t sim_world_input_drive(SimWorld* world, SimObjectId actor, SimObjectId body, int32_t on)
{
    const auto* system = sim::findWritableSystem<sim::RigidBodiesSystem>(world);
    if (!system || (on != 0 && on != 1) || body >= sim::kMaxEncodableId)
        return 0;
    const int row = world->state.drives.find(body);
    if (row < 0)
        return 0;
    if (actor != SIM_NO_OBJECT)
    {
        const sim::Object* who = world->state.objects.find(actor);
        if (!who || who->kind != SIM_OBJECT_CHARACTER || !(system->switchReach(row) > 0.0f))
            return 0;
    }
    sim::Input in;
    in.actor = actor;
    in.kind = sim::InputKind::DriveSwitch;
    in.flags = static_cast<std::uint32_t>(on);
    in.values[0] = static_cast<float>(body);
    world->state.inputs.push(in);
    return 1;
}

extern "C" int32_t sim_world_drive(const SimWorld* world, int32_t index, SimDrive* out)
{
    if (!world || !out || index < 0 || static_cast<std::size_t>(index) >= world->state.drives.rows.size())
        return 0;
    const sim::Drive& d = world->state.drives.rows[static_cast<std::size_t>(index)];
    out->body = d.body;
    out->on = d.on;
    out->target = d.target;
    out->angle = d.angle;
    out->speed = d.speed;
    return 1;
}

int32_t sim_world_cable_count(const SimWorld* world)
{
    const auto* system = sim::findSystem<sim::RigidBodiesSystem>(world);
    return system ? system->cableCount() : 0;
}

int32_t sim_world_cable(const SimWorld* world, int32_t index, SimCable* out)
{
    const auto* system = sim::findSystem<sim::RigidBodiesSystem>(world);
    return system && out && system->cable(index, *out) ? 1 : 0;
}

int32_t sim_world_input_plug(SimWorld* world, SimObjectId actor, SimObjectId plug, int32_t seated)
{
    const auto* system = sim::findWritableSystem<sim::RigidBodiesSystem>(world);
    if (!system || (seated != 0 && seated != 1))
        return 0;
    const sim::Object* who = world->state.objects.find(actor);
    if (!who || who->kind != SIM_OBJECT_CHARACTER || plug >= sim::kMaxEncodableId || !system->isPlug(plug))
        return 0;
    sim::Input in;
    in.actor = actor;
    in.kind = sim::InputKind::PlugSeat;
    in.flags = static_cast<std::uint32_t>(seated);
    in.values[0] = static_cast<float>(plug);
    world->state.inputs.push(in);
    return 1;
}
