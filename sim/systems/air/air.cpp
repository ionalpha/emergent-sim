#include "scene/aspects.hpp"
#include "sim/air.h"
#include "world/world.hpp"

#include <cmath>
#include <string>

namespace sim
{
// A fan rotor: the prop the jet blows from. Its speed comes from the motor that turns it.
struct Fan
{
    Vec3 outlet;      // unit vector in the prop's own frame: the way the air leaves
    float speed;      // m/s at the outlet when the rotor turns at `rated`
    float rated;      // rad/s
};

bool readFan(scene::AspectRead& in)
{
    scene::Reader r(in.block, in.where, in.error);
    double outlet[3]{}, speed = 0, rated = 0;
    if (r.vec3("outlet", -1000, 1000, false, outlet))
    {
        const double len = std::sqrt(outlet[0] * outlet[0] + outlet[1] * outlet[1] + outlet[2] * outlet[2]);
        if (!(len > 0.0))
            r.fail("outlet", "must not be the zero vector");
        for (double& c : outlet)
            c /= len;
    }
    r.number("speed_m_s", 0, 12, false, speed);
    r.number("rated_rad_s", 0, 47, true, rated);
    if (!r.finish())
        return false;
    if (in.prop.isStatic)
    {
        in.error = in.where + ": a fan rotor must be free to turn, not static";
        return false;
    }
    const Fan fan{{static_cast<float>(outlet[0]), static_cast<float>(outlet[1]), static_cast<float>(outlet[2])},
                  static_cast<float>(speed), static_cast<float>(rated)};
    scene::putAspect(in.bytes, fan);
    return true;
}

void registerAspects_air(scene::AspectRegistry& registry)
{
    scene::AspectInfo info;
    info.name = "fan";
    info.read = &readFan;
    registry.add(info);
}

static Vec3 rotated(Quat q, Vec3 v)
{
    const Vec3 u{q.x, q.y, q.z};
    const Vec3 crossProduct{u.y * v.z - u.z * v.y, u.z * v.x - u.x * v.z, u.x * v.y - u.y * v.x};
    return v * (1.0f - 2.0f * dot(u, u)) + u * (2.0f * dot(u, v)) + crossProduct * (2.0f * q.w);
}

class AirSystem final : public System
{
public:
    struct Mount
    {
        Fan fan;
        std::size_t index; // the rotor in the object table
        std::size_t drive; // the row of world.drives whose motor turns it
    };
    std::vector<Mount> mounts;

    // Everything the jets and wakes come from (poses and the motors' measured speeds) is world
    // state another system hashes, and the scene is hashed with the world.
    void hashState(Hasher&) const override {}
    bool restoreFrom(const System&) override { return true; }

    void step(WorldState& world) override { publish(world); }

    void publish(WorldState& world) const
    {
        auto& air = world.air;
        air.jets.clear();
        for (const auto& [fan, index, drive] : mounts)
        {
            const Object& o = world.objects[index];
            const float rotor = world.drives.rows[drive].speed;
            // Air speed from a fan grows in step with its rotor speed, whichever way it turns.
            const float speed = fan.speed * std::fabs(rotor) / fan.rated;
            const Vec3 axis = rotated(o.rotation, fan.outlet);
            air.jets.push_back({o.position, axis * (1.0f / length(axis)), speed, rotor});
        }
        air.wakes.clear();
        for (std::size_t i = 0; i < world.objects.size(); ++i)
        {
            const Object& o = world.objects[i];
            if (o.isStatic || dot(o.extents, o.extents) < 0.075f * 0.075f)
                continue;
            const Vec3 motion = o.position - o.previousPosition;
            const float d2 = dot(motion, motion);
            if (d2 < 0.00000045f || d2 > 2.25f)
                continue;
            const float radius = std::max(o.extents.x, o.extents.z);
            air.wakes.push_back({o.previousPosition, motion, {radius, o.extents.y, radius}, 1.0f / d2});
        }
    }
};

std::unique_ptr<System> createSystem_air(SystemContext& context)
{
    auto system = std::make_unique<AirSystem>();
    constexpr auto id = scene::aspectId("fan");
    const auto* list = context.scene ? context.scene->placementsWith(id) : nullptr;
    if (list)
    {
        for (auto placement : *list)
        {
            const auto& prop = context.scene->props[context.scene->placements[placement].prop];
            std::size_t size = 0;
            const auto* bytes = prop.aspect(id, &size);
            Fan fan{};
            if (!scene::aspectCopy(bytes, size, fan) || placement >= context.world.placedIndices.size())
            {
                context.world.fault = "air: invalid fan block";
                return nullptr;
            }
            const std::size_t index = context.world.placedIndices[placement];
            const int drive = context.world.drives.find(context.world.objects[index].id);
            if (drive < 0)
            {
                // Without a motor nothing turns the rotor, and a fan that cannot turn is a mistake
                // in the scene, not still air.
                context.world.fault = "air: the fan '" + prop.id + "' at placement " + std::to_string(placement) +
                                      " is not turned by any joint's motor";
                return nullptr;
            }
            system->mounts.push_back({fan, index, static_cast<std::size_t>(drive)});
        }
    }
    context.world.air.jets.reserve(system->mounts.size());
    context.world.air.wakes.reserve(context.world.objects.size());
    system->publish(context.world);
    return system;
}

static void copyVector(float* out, Vec3 v)
{
    out[0] = v.x;
    out[1] = v.y;
    out[2] = v.z;
}
} // namespace sim

int sim_air_fan(const SimWorld* world, int index, SimFan* out)
{
    if (!world || !out || static_cast<std::size_t>(index) >= world->state.air.jets.size())
        return 0;
    const auto& jet = world->state.air.jets[static_cast<std::size_t>(index)];
    sim::copyVector(out->hub, jet.hub);
    sim::copyVector(out->direction, jet.axis);
    out->outlet_m_s = jet.speed;
    out->rotor_rad_s = jet.rotor;
    return 1;
}

int sim_air_wake(const SimWorld* world, int index, SimWake* out)
{
    if (!world || !out || static_cast<std::size_t>(index) >= world->state.air.wakes.size())
        return 0;
    const auto& wake = world->state.air.wakes[static_cast<std::size_t>(index)];
    sim::copyVector(out->start, wake.start);
    sim::copyVector(out->motion, wake.motion);
    sim::copyVector(out->half_size, wake.half);
    return 1;
}

int sim_air_sample(const SimWorld* world, const float point[3], float velocity[3])
{
    if (!world || !point || !velocity)
        return 0;
    const sim::Vec3 p{point[0], point[1], point[2]};
    if (!sim::isFinite(p))
        return 0;
    sim::copyVector(velocity, world->state.air.sample(p));
    return 1;
}
