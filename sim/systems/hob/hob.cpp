#include "hob.hpp"

#include "sim/hob.h"
#include "world/world.hpp"

#include <cmath>

namespace sim
{
namespace
{
// Ids reach the step as a float input value, which is exact only below 2^24.
constexpr SimObjectId kMaxEncodableId = 1u << 24;
} // namespace

bool HobSystem::restoreFrom(const System& source)
{
    const auto& other = static_cast<const HobSystem&>(source);
    if (other.m_units.size() != m_units.size())
        return false;
    for (std::size_t i = 0; i < m_units.size(); ++i)
        m_units[i].on = other.m_units[i].on;
    return true;
}

void HobSystem::hashState(Hasher& h) const
{
    // A world with no hob hashes exactly what it did before this system existed.
    if (m_units.empty())
        return;
    for (const HobUnit& u : m_units)
        h.value(static_cast<std::uint8_t>(u.on ? 1 : 0));
}

int HobSystem::findHob(const WorldState& world, SimObjectId id) const
{
    for (std::size_t i = 0; i < m_units.size(); ++i)
        if (m_units[i].placement < world.placedIds.size() && world.placedIds[m_units[i].placement] == id)
            return static_cast<int>(i);
    return -1;
}

int HobSystem::state(const WorldState& world, SimObjectId id) const
{
    const int i = findHob(world, id);
    return i < 0 ? -1 : (m_units[static_cast<std::size_t>(i)].on ? 1 : 0);
}

void HobSystem::step(WorldState& world)
{
    if (m_units.empty())
        return;

    // Switches first, in the order they were queued, so the last one for a hob counts.
    for (const Input& in : world.inputs.pending())
    {
        if (in.kind != InputKind::HobSwitch)
            continue;
        const Object* actor = world.objects.find(in.actor);
        if (!actor || actor->kind != SIM_OBJECT_CHARACTER)
            continue;
        const auto id = static_cast<SimObjectId>(in.values[0]);
        const int index = findHob(world, id);
        if (index < 0 || (in.flags != 0 && in.flags != 1))
            continue;
        HobUnit& unit = m_units[static_cast<std::size_t>(index)];
        const Object* hob = world.objects.find(id);
        if (!hob || length(hob->position - actor->position) > unit.reachM)
            continue;
        unit.on = in.flags == 1;
    }

    // Heat goes to every loose box whose bottom face rests on the top face, inside its footprint.
    // Hobs are not rotated; the footprint is the box's own x and z extents.
    for (const HobUnit& unit : m_units)
    {
        if (!unit.on || unit.placement >= world.placedIds.size())
            continue;
        const Object* hob = world.objects.find(world.placedIds[unit.placement]);
        if (!hob)
            continue;
        const float top = hob->position.y + unit.half.y;
        // Millijoules per step: W * 1000 mJ/J / 60 steps/s, rounded to whole millijoules.
        const auto energy = static_cast<std::int64_t>(std::llround(static_cast<double>(unit.powerW) * 1000.0 *
                                                                     static_cast<double>(SIM_STEP_SECONDS)));
        if (energy <= 0)
            continue;
        const auto limit = static_cast<std::int32_t>(std::llround(static_cast<double>(unit.maxC) * 1000.0));
        for (std::size_t i = 0; i < world.objects.size(); ++i)
        {
            const Object& o = world.objects[i];
            if (o.isStatic || o.shape != SIM_SHAPE_BOX || o.kind == SIM_OBJECT_CHARACTER)
                continue;
            const float bottom = o.position.y - o.extents.y;
            if (std::fabs(bottom - top) > unit.contactM)
                continue;
            if (std::fabs(o.position.x - hob->position.x) > unit.half.x ||
                std::fabs(o.position.z - hob->position.z) > unit.half.z)
                continue;
            world.contactHeat.push({o.id, hob->id, energy, limit});
        }
    }
}

std::unique_ptr<System> createSystem_hob(SystemContext& context)
{
    std::vector<HobUnit> units;
    if (context.scene)
    {
        for (std::size_t i = 0; i < context.scene->placements.size(); ++i)
        {
            const scene::Prop& prop = context.scene->props[context.scene->placements[i].prop];
            if (!prop.hob)
                continue;
            HobUnit u;
            u.placement = i;
            u.half = prop.half;
            u.powerW = prop.hob->powerW;
            u.maxC = prop.hob->maxC;
            u.reachM = prop.hob->reachM;
            u.contactM = prop.hob->contactM;
            units.push_back(u);
        }
    }
    return std::make_unique<HobSystem>(std::move(units));
}
} // namespace sim

extern "C" {

int32_t sim_world_input_hob(SimWorld* world, SimObjectId actor, SimObjectId hob, int32_t on)
{
    auto* system = sim::findSystem<sim::HobSystem>(world);
    if (!system || !world->state.fault.empty())
        return 0;
    if (on != 0 && on != 1)
        return 0;
    const sim::Object* who = world->state.objects.find(actor);
    if (!who || who->kind != SIM_OBJECT_CHARACTER)
        return 0;
    if (hob >= sim::kMaxEncodableId || system->findHob(world->state, hob) < 0)
        return 0;
    sim::Input input;
    input.actor = actor;
    input.kind = sim::InputKind::HobSwitch;
    input.flags = static_cast<std::uint32_t>(on);
    input.values[0] = static_cast<float>(hob);
    world->state.inputs.push(input);
    return 1;
}

int32_t sim_world_hob_state(const SimWorld* world, SimObjectId hob)
{
    const auto* system = sim::findSystem<sim::HobSystem>(world);
    return system ? system->state(world->state, hob) : -1;
}

} // extern "C"
