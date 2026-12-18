#include "scene/aspects.hpp"
#include "sim/air.h"
#include "world/world.hpp"

namespace sim
{
struct Fan
{
    Vec3 offset;
    float speed, slope;
    std::uint32_t period, rotor;
};

bool readBehavior(scene::AspectRead& in)
{
    scene::Reader r(in.block, in.where, in.error);
    std::string kind;
    if (r.text("kind", kind) && kind != "oscillating_fan")
        r.fail("kind", "expected oscillating_fan");
    double offset[3]{}, speed = 0, slope = 0;
    std::int64_t period = 0, rotor = 0;
    r.vec3("hub_m", -4, 4, false, offset);
    r.number("speed_m_s", 0, 12, false, speed);
    r.number("sweep_slope", 0, 3, false, slope);
    r.integer("period_steps", 60, 36000, period);
    r.integer("rotor_steps", 6, 3600, rotor);
    if (!r.finish())
        return false;
    if (!in.prop.isStatic)
    {
        in.error = in.where + ": fan requires a static mount";
        return false;
    }
    const Fan fan{{static_cast<float>(offset[0]), static_cast<float>(offset[1]), static_cast<float>(offset[2])},
                  static_cast<float>(speed), static_cast<float>(slope),
                  static_cast<std::uint32_t>(period), static_cast<std::uint32_t>(rotor)};
    scene::putAspect(in.bytes, fan);
    return true;
}

void registerAspects_air(scene::AspectRegistry& registry)
{
    scene::AspectInfo info;
    info.name = "behavior";
    info.read = &readBehavior;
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
        std::size_t index;
    };
    std::vector<Mount> mounts;

    // Only immutable scene data and the world clock drive the next step.
    void hashState(Hasher&) const override {}
    bool restoreFrom(const System&) override { return true; }

    void step(WorldState& world) override { publish(world, world.steps + 1); }

    void publish(WorldState& world, std::uint64_t tick) const
    {
        auto& air = world.air;
        air.jets.clear();
        for (const auto& [fan, index] : mounts)
        {
            const Object& o = world.objects[index];
            const float phase = static_cast<float>(tick % fan.period) / static_cast<float>(fan.period);
            const float t = 1.0f - std::abs(2.0f * phase - 1.0f);
            const float slope = fan.slope * (2.0f * t * t * (3.0f - 2.0f * t) - 1.0f);
            const Vec3 axis = rotated(o.rotation, {-1.0f, 0.0f, slope});
            const float turns = static_cast<float>(tick % fan.rotor) / static_cast<float>(fan.rotor);
            air.jets.push_back({o.position + rotated(o.rotation, fan.offset), axis * (1.0f / length(axis)),
                                fan.speed, fan.speed > 0 ? turns : 0.0f});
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
    constexpr auto id = scene::aspectId("behavior");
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
                context.world.fault = "air: invalid behavior mount";
                break;
            }
            system->mounts.push_back({fan, context.world.placedIndices[placement]});
        }
    }
    context.world.air.jets.reserve(system->mounts.size());
    context.world.air.wakes.reserve(context.world.objects.size());
    system->publish(context.world, 0);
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
    out->turns = jet.turns;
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
