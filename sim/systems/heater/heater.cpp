#include "heater.hpp"

#include "sim/heater.h"
#include "world/world.hpp"

#include <cmath>

namespace sim
{
namespace
{
// Ids reach the step as a float input value, which is exact only below 2^24.
constexpr SimObjectId kMaxEncodableId = 1u << 24;
// A heater without a max_c never stops a body from taking heat; the largest max_c a scene may name
// (1000 degrees) is far above anything a body here reaches.
constexpr std::int32_t kNoLimitMc = 1000 * 1000;
} // namespace

bool HeaterSystem::restoreFrom(const System& source)
{
    const auto& other = static_cast<const HeaterSystem&>(source);
    return other.m_units.size() == m_units.size();
}

void HeaterSystem::hashState(Hasher& h) const
{
    // A world with no heater hashes exactly what it did before this system existed.
    if (m_units.empty() || !m_world)
        return;
    for (std::uint8_t on : m_world->heaterOn)
        h.value(on);
}

int HeaterSystem::findHeater(const WorldState& world, SimObjectId id) const
{
    for (std::size_t i = 0; i < m_units.size(); ++i)
        if (m_units[i].placement < world.placedIds.size() && world.placedIds[m_units[i].placement] == id)
            return static_cast<int>(i);
    return -1;
}

int HeaterSystem::state(const WorldState& world, SimObjectId id) const
{
    const int i = findHeater(world, id);
    if (i < 0 || static_cast<std::size_t>(i) >= world.heaterOn.size())
        return -1;
    return world.heaterOn[static_cast<std::size_t>(i)] ? 1 : 0;
}

void HeaterSystem::step(WorldState& world)
{
    m_world = &world;
    if (m_units.empty())
        return;

    // Switches first, in the order they were queued, so the last one for a heater counts.
    for (const Input& in : world.inputs.pending())
    {
        if (in.kind != InputKind::HeaterSwitch)
            continue;
        const Object* actor = world.objects.find(in.actor);
        if (!actor || actor->kind != SIM_OBJECT_CHARACTER)
            continue;
        const auto id = static_cast<SimObjectId>(in.values[0]);
        const int index = findHeater(world, id);
        if (index < 0 || (in.flags != 0 && in.flags != 1))
            continue;
        const HeaterUnit& unit = m_units[static_cast<std::size_t>(index)];
        const Object* heater = world.objects.find(id);
        if (!unit.switched || !heater || length(heater->position - actor->position) > unit.reachM)
            continue;
        world.heaterOn[static_cast<std::size_t>(index)] = static_cast<std::uint8_t>(in.flags);
    }

    // Heat goes to every loose box whose bottom face rests on the top face, inside its footprint.
    // Heaters are not rotated; the footprint is the box's own x and z extents. A heater that warms
    // the air is delivered by the heat system, which reads the switch above on the next step.
    for (std::size_t u = 0; u < m_units.size(); ++u)
    {
        const HeaterUnit& unit = m_units[u];
        if (!unit.resting || !world.heaterOn[u] || unit.placement >= world.placedIds.size())
            continue;
        const Object* heater = world.objects.find(world.placedIds[unit.placement]);
        if (!heater)
            continue;
        const float top = heater->position.y + unit.half.y;
        // Millijoules per step: W * 1000 mJ/J / 60 steps/s, rounded to whole millijoules.
        const auto energy = static_cast<std::int64_t>(std::llround(static_cast<double>(unit.powerW) * 1000.0 *
                                                                     static_cast<double>(SIM_STEP_SECONDS)));
        if (energy <= 0)
            continue;
        // Without a limit nothing stops the heat but the object's own temperature: the largest
        // limit a temperature can hold.
        const std::int32_t limit = unit.limited ? static_cast<std::int32_t>(std::llround(static_cast<double>(unit.maxC) * 1000.0))
                                                : kNoLimitMc;
        for (std::size_t i = 0; i < world.objects.size(); ++i)
        {
            const Object& o = world.objects[i];
            if (o.isStatic || o.shape != SIM_SHAPE_BOX || o.kind == SIM_OBJECT_CHARACTER)
                continue;
            const float bottom = o.position.y - o.extents.y;
            if (std::fabs(bottom - top) > unit.contactM)
                continue;
            if (std::fabs(o.position.x - heater->position.x) > unit.half.x ||
                std::fabs(o.position.z - heater->position.z) > unit.half.z)
                continue;
            world.contactHeat.push({o.id, heater->id, energy, limit});
        }
    }
}

std::unique_ptr<System> createSystem_heater(SystemContext& context)
{
    std::vector<HeaterUnit> units;
    if (context.scene)
    {
        for (std::uint32_t placement : context.scene->heaters)
        {
            const scene::Prop& prop = context.scene->props[context.scene->placements[placement].prop];
            const scene::Heater& heater = *prop.heater;
            HeaterUnit u;
            u.placement = placement;
            u.half = prop.half;
            u.resting = heater.warms == scene::Heater::Warms::Resting;
            u.switched = heater.switched;
            u.powerW = heater.powerW;
            u.limited = heater.maxC.has_value();
            u.maxC = heater.maxC.value_or(0.0f);
            u.reachM = heater.reachM;
            u.contactM = heater.contactM;
            units.push_back(u);
        }
    }
    // A heater with a switch starts off; one without is always on.
    context.world.heaterOn.assign(units.size(), 1);
    for (std::size_t i = 0; i < units.size(); ++i)
        if (units[i].switched)
            context.world.heaterOn[i] = 0;
    return std::make_unique<HeaterSystem>(std::move(units), &context.world);
}
} // namespace sim

extern "C" {

int32_t sim_world_input_heater(SimWorld* world, SimObjectId actor, SimObjectId heater, int32_t on)
{
    auto* system = sim::findSystem<sim::HeaterSystem>(world);
    if (!system || !world->state.fault.empty())
        return 0;
    if (on != 0 && on != 1)
        return 0;
    const sim::Object* who = world->state.objects.find(actor);
    if (!who || who->kind != SIM_OBJECT_CHARACTER)
        return 0;
    if (heater >= sim::kMaxEncodableId)
        return 0;
    const int index = system->findHeater(world->state, heater);
    if (index < 0 || !system->hasSwitch(index))
        return 0;
    sim::Input input;
    input.actor = actor;
    input.kind = sim::InputKind::HeaterSwitch;
    input.flags = static_cast<std::uint32_t>(on);
    input.values[0] = static_cast<float>(heater);
    world->state.inputs.push(input);
    return 1;
}

int32_t sim_world_heater_state(const SimWorld* world, SimObjectId heater)
{
    const auto* system = sim::findSystem<sim::HeaterSystem>(world);
    return system ? system->state(world->state, heater) : -1;
}

} // extern "C"
