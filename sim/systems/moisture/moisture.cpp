#include "world/system.hpp"
#include "world/world.hpp"
#include "spill.hpp"

#include <optional>

#include <algorithm>
#include <string_view>

namespace sim
{
namespace
{
using Amount = std::int64_t;

struct Holder
{
    std::size_t index;
    Amount water;
    Amount capacity; // mJ/K
    Amount energy;   // mJ relative to zero Celsius
    Amount request = 0;

    Amount temperature() const { return energy * 1000 / capacity; } // millidegrees Celsius
};

struct Trace
{
    Amount evaporated = 0;
    Amount condensed = 0;
    Amount absorbed = 0;
    Amount wiped = 0;
};

class Moisture final : public System
{
public:
    std::optional<Spill> spill;

    explicit Moisture(const Scene& scene) : m_scene(&scene)
    {
        const auto& d = scene.desc;
        const double edge = d.cell_size;
        const double volume = edge * edge * edge * d.cells_x * d.cells_y * d.cells_z;
        m_airCapacity = static_cast<Amount>(std::clamp(volume * scene.airCapacity * 1000.0, 1.0, 1.0e10));
        m_grid = d.ambient_heat;
        m_airEnergy = m_airCapacity * m_grid / SIM_FIXED_ONE;
        m_air = saturation(m_airEnergy * 1000 / m_airCapacity) * scene.humidityPermille / 1000;
        for (std::size_t i = 0; i < scene.props.size(); ++i)
        {
            const auto& p = scene.props[i];
            const auto& mat = scene.materials[static_cast<std::size_t>(p.materialIndex)];
            const auto& e = p.extents;
            const double radius = e.x;
            const double bulk = p.shape == SIM_SHAPE_CAPSULE
                ? 3.141592653589793 * radius * radius * (2.0 * e.y + 4.0 * radius / 3.0)
                : 8.0 * e.x * e.y * e.z;
            const auto capacity = static_cast<Amount>(std::clamp(
                bulk * mat.densityKgM3 * mat.specificHeatJKgK * 1000.0, 1.0, 1.0e10));
            Amount energy = p.initialC == INT32_MIN ? capacity * m_grid / SIM_FIXED_ONE : capacity * p.initialC;
            if (mat.hasSurfaceC)
                energy = capacity * mat.surfaceC;
            m_holders.push_back({i, p.waterMg, capacity, energy});
        }
        std::sort(m_holders.begin(), m_holders.end(), [&](const Holder& a, const Holder& b) {
            return scene.props[a.index].id < scene.props[b.index].id;
        });
    }

    bool restoreFrom(const System& source) override
    {
        const auto& original = static_cast<const Moisture&>(source);
        if (m_scene != original.m_scene)
            return false;
        *this = original;
        return true;
    }

    void hashState(Hasher& h) const override
    {
        if (spill)
            spill->hash(h);
        h.value(m_air);
        h.value(m_airEnergy);
        h.value(m_grid);
        h.value(m_exported);
        h.value(m_boundary);
        for (const auto& b : m_holders)
        {
            h.value(b.water);
            h.value(b.energy);
        }
    }

    void step(WorldState& world) override
    {
        if (spill)
            spill->step();
        m_trace = {};
        const Amount grid = world.airTemperatureFixed;
        // Integrate the change in the grid mean, preserving feedback from earlier exchanges.
        const Amount supplied = m_airCapacity * grid / SIM_FIXED_ONE - m_airCapacity * m_grid / SIM_FIXED_ONE;
        m_airEnergy += supplied;
        m_boundary += supplied;
        m_grid = grid;

        // Heat handed over by contact (a heater under a pan). It comes from outside this system's
        // bodies, so it is booked as boundary input like the grid's. The giver never warms a body
        // past its own limit, so a body hotter than that limit takes nothing.
        for (const ContactHeat& c : world.contactHeat.pending())
        {
            for (auto& b : m_holders)
            {
                if (b.index >= world.placedIds.size() || world.placedIds[b.index] != c.object)
                    continue;
                const Amount room = static_cast<Amount>(c.limitMc) * b.capacity / 1000 - b.energy;
                const Amount applied = std::clamp<Amount>(c.energyMj, 0, std::max<Amount>(0, room));
                b.energy += applied;
                m_boundary += applied;
                break;
            }
        }

        // A single dry-air reservoir exchanges sensible energy with the finite bodies.
        // The smaller capacity limits each exchange. Both sides keep the exact integer delta.
        for (auto& b : m_holders)
        {
            const auto& mat = material(b);
            if (mat.hasSurfaceC)
                continue;
            const Amount difference = b.temperature() - m_airEnergy * 1000 / m_airCapacity;
            const Amount flow = difference * std::min(m_airCapacity, b.capacity) / (1000 * m_scene->exchangeDivisor);
            b.energy -= flow;
            m_airEnergy += flow;
        }

        Amount demand = 0;
        Amount release = 0;
        for (auto& b : m_holders)
        {
            const auto& mat = material(b);
            const Amount rate = mat.rateMgPerStep;
            const Amount limit = saturation(b.temperature());
            b.request = 0;
            if (m_air > limit || (!mat.film && !mat.wipes && m_air > limit * m_scene->absorbPermille / 1000))
            {
                const Amount threshold = mat.film || mat.wipes ? limit : limit * m_scene->absorbPermille / 1000;
                const Amount thermalRoom = mat.hasSurfaceC ? rate :
                    std::max<Amount>(0, (1000 * b.capacity - b.energy) / m_scene->latent);
                b.request = std::min({rate, mat.capacityMg - b.water, m_air - threshold, thermalRoom});
                demand += b.request;
            }
            else if (m_air < limit && b.water > 0)
            {
                const Amount available = std::max<Amount>(0, (b.energy + 100 * b.capacity) / m_scene->latent);
                b.request = -std::min({rate, b.water, limit - m_air, available});
                release -= b.request;
            }
        }

        // Allocate from the same starting air mass. New vapour is available next step.
        Amount take = std::min(demand, m_air);
        Amount give = std::min(release, std::max<Amount>(0, saturation(m_airEnergy * 1000 / m_airCapacity) - m_air));
        for (auto& b : m_holders)
        {
            if (!b.request)
                continue;
            const auto& mat = material(b);
            const Amount delta = b.request > 0 ? share(b.request, demand, take) : -share(-b.request, release, give);
            b.request = delta; // Only the settled film gain is too new to wipe this step.
            b.water += delta;
            m_air -= delta;
            if (mat.hasSurfaceC)
                m_boundary -= delta * m_scene->latent;
            else
                b.energy += delta * m_scene->latent;
            if (delta < 0)
                m_trace.evaporated -= delta;
            else if (mat.film)
                m_trace.condensed += delta;
            else
                m_trace.absorbed += delta;
        }
        if (world.wipeActor != SIM_NO_OBJECT)
            wipe(world);
        if (m_scene->open)
        {
            const Amount lost = m_air * m_scene->exportPermille / 1000;
            m_exported += lost;
            m_air -= lost;
        }
    }

    Amount measure(const char* key) const override
    {
        const std::string_view k(key);
        if (k == "evaporated_mg") return m_trace.evaporated;
        if (k == "condensed_mg") return m_trace.condensed;
        if (k == "absorbed_mg") return m_trace.absorbed;
        if (k == "wiped_mg") return m_trace.wiped;
        if (k == "air_mg") return m_air;
        if (k == "exported_mg") return m_exported;
        if (k == "exported_mj") return m_exported * m_scene->latent;
        if (k == "boundary_mj") return m_boundary;
        if (k == "air_mc") return m_airEnergy * 1000 / m_airCapacity;
        Amount total = m_air, cloth = 0, glass = 0, energy = m_airEnergy + m_air * m_scene->latent;
        for (const auto& b : m_holders)
        {
            const auto& id = m_scene->props[b.index].id;
            if (k.starts_with("holder:") && k.substr(7) == id) return b.water;
            if (k.starts_with("temperature_mc:") && k.substr(15) == id) return b.temperature();
            if (material(b).wipes) cloth += b.water;
            if (material(b).film) glass += b.water;
            total += b.water;
            energy += b.energy;
        }
        if (k == "water_mg") return total;
        if (k == "energy_mj") return energy;
        if (k == "towel_mg") return cloth;
        if (k == "glass_mg") return glass;
        return INT64_MIN;
    }

private:
    const MaterialDesc& material(const Holder& b) const
    {
        return m_scene->materials[static_cast<std::size_t>(m_scene->props[b.index].materialIndex)];
    }

    Amount saturation(Amount mc) const
    {
        // Split the product to retain integer precision without overflowing on large scenes.
        const Amount divisor = 20000000LL * m_scene->airCapacity;
        const Amount scaled = m_airCapacity * std::clamp<Amount>(mc, 0, 100000);
        return (scaled / divisor) * m_scene->saturationAt20 +
               (scaled % divisor) * m_scene->saturationAt20 / divisor;
    }

    static Amount share(Amount request, Amount& demand, Amount& remaining)
    {
        const Amount accepted = remaining * request / demand;
        demand -= request;
        remaining -= accepted;
        return accepted;
    }

    void wipe(const WorldState& world)
    {
        const auto* actor = world.objects.find(world.wipeActor);
        if (!actor || world.placedIndices.size() != m_holders.size())
            return;
        auto distance = [&](const Holder& b) {
            return length(world.objects[world.placedIndices[b.index]].position - actor->position);
        };
        const float reach = static_cast<float>(m_scene->reachMm) / 1000.0f;
        Holder* towel = nullptr;
        for (auto& b : m_holders)
            if (material(b).wipes && distance(b) <= reach && (!towel || distance(b) < distance(*towel)))
                towel = &b;
        if (!towel)
            return;
        for (auto& b : m_holders)
        {
            if (&b == towel || !material(b).film || distance(b) > reach)
                continue;
            const Amount moved = std::min(b.water - std::max<Amount>(0, b.request),
                                          material(*towel).capacityMg - towel->water);
            b.water -= moved;
            towel->water += moved;
            m_trace.wiped += moved;
        }
    }

    const Scene* m_scene;
    std::vector<Holder> m_holders;
    Amount m_airCapacity = 0;
    Amount m_air = 0;
    Amount m_grid = 0;
    Amount m_airEnergy = 0;
    Amount m_boundary = 0;
    Amount m_exported = 0;
    Trace m_trace;
};
} // namespace

std::unique_ptr<System> createSystem_moisture(SystemContext& context)
{
    return std::make_unique<Moisture>(*context.world.scene);
}
} // namespace sim

int sim_world_spill(SimWorld* world, SimObjectId actor, const SimSpillInput* input)
{
    auto* m = sim::findSystem<sim::Moisture>(world);
    if (!m || actor != SIM_NO_OBJECT || !input)
        return 0;
    if (m->spill)
        return m->spill->queue(*input);
    sim::Spill trial;
    if (!trial.queue(*input))
        return 0;
    m->spill = trial;
    return 1;
}

int sim_world_spill_read(const SimWorld* world, SimSpillState* out)
{
    const auto* m = sim::findSystem<sim::Moisture>(world);
    if (!out || !m || !m->spill || !m->spill->controls.fill)
        return 0;
    *out = m->spill->state;
    return 1;
}
