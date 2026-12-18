#include "world/system.hpp"
#include "world/world.hpp"
#include "spill.hpp"
#include "aquarium.hpp"
#include "scene/aspects.hpp"
#include "store.hpp"
#include "core/humid_tables.hpp"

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
    Amount dry;      // mJ/K of the body alone
    Amount energy;   // mJ of the body (the vessel's metal) relative to zero Celsius
    Amount waterEnergy = 0;    // mJ of a vessel's water, same zero; the water warms apart from the metal
    Amount wall = 0;           // uJ per K per step across the vessel's floor, metal to water
    Amount request = 0;
    bool vessel = false;       // open vessel: its water adds heat capacity and can boil
    Amount vesselCapacity = 0; // mg, most a vessel holds
    Amount vesselRate = 0;     // mg per step, most a vessel loses to the air below boiling
    Amount waterHeat = 0;      // J/(kg K) of the water in a vessel
    Amount couple = 0;         // uJ per K per step to the air; 0 uses the room-wide divisor
    Amount store = 0;          // mJ taken from the heater and not yet enough for one more mg of vapour
    Amount lastEvaporated = 0; // mg that left this step
    bool boiling = false;

    // mJ/K of the body alone. Liquid held by a porous body or a film does not change it.
    Amount capacity() const { return dry; }
    Amount temperature() const { return energy * 1000 / dry; } // millidegrees Celsius
    // A vessel's water has its own heat capacity and its own temperature.
    Amount waterCapacity() const { return vessel ? water * waterHeat / 1000 : 0; }
    Amount waterTemperature() const { return waterCapacity() > 0 ? waterEnergy * 1000 / waterCapacity() : temperature(); }
    bool wet() const { return vessel && water > 0; }
    // What the air and the vapour see: the water's surface when there is water, else the body.
    Amount surfaceTemperature() const { return wet() ? waterTemperature() : temperature(); }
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
    std::optional<Aquarium> tank;

    bool configure(SystemContext& c)
    {
        constexpr auto id = scene::aspectId("aquarium");
        const auto* list = c.scene ? c.scene->placementsWith(id) : nullptr;
        if (!list || list->empty())
            return true;
        const auto i = list->front();
        const auto& p = c.scene->props[c.scene->placements[i].prop];
        std::size_t n{};
        const auto* bytes = p.aspect(id, &n);
        tank.emplace();
        if (list->size() != 1 || !p.isStatic || i >= m_scene->props.size() ||
            !m_scene->props[i].vesselCapacityMg || !scene::aspectCopy(bytes, n, tank->profile))
            return false;
        tank->index = i;
        tank->oxygen = m_scene->props[i].waterMg * tank->profile.initial / 1000000;
        return true;
    }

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
            constexpr double pi = 3.141592653589793;
            const bool cylinder = p.shape == SIM_SHAPE_CYLINDER;
            const double baseArea = cylinder ? pi * radius * radius : 4.0 * e.x * e.z;
            const double bulk = p.shape == SIM_SHAPE_CAPSULE
                ? 3.141592653589793 * radius * radius * (2.0 * e.y + 4.0 * radius / 3.0)
                : 2.0 * baseArea * e.y;
            const auto capacity = static_cast<Amount>(std::clamp(
                bulk * mat.densityKgM3 * mat.specificHeatJKgK * 1000.0, 1.0, 1.0e10));
            Holder holder{i, p.waterMg, capacity, 0};
            if (p.vesselCapacityMg > 0)
            {
                holder.vessel = true;
                holder.vesselCapacity = p.vesselCapacityMg;
                holder.vesselRate = p.vesselEvaporationMgPerStep;
                holder.waterHeat = scene.waterHeat;
            }
            if (mat.airCouplingWM2K > 0)
            {
                // A hollow vessel's exposed area can differ from its collision envelope.
                const double outside = p.shape == SIM_SHAPE_CAPSULE
                    ? 4.0 * 3.141592653589793 * radius * radius + 4.0 * 3.141592653589793 * radius * e.y
                    : cylinder ? 2.0 * baseArea + 4.0 * pi * radius * e.y
                    : 8.0 * (e.x * e.y + e.y * e.z + e.z * e.x);
                const double area = p.exposedAreaCm2 ? p.exposedAreaCm2 / 10000.0 : outside;
                holder.couple = static_cast<Amount>(std::clamp(area * mat.airCouplingWM2K * 1.0e6 / 60.0, 1.0, 1.0e12));
            }
            if (holder.vessel)
            {
                // Floor area (the water's contact with the metal) times W/(m^2 K), per step, in uJ per K.
                holder.wall = static_cast<Amount>(std::clamp(baseArea * scene.wallCoupling * 1.0e6 / 60.0, 1.0, 1.0e12));
            }
            const Amount total = holder.capacity();
            holder.energy = p.initialC == INT32_MIN ? total * m_grid / SIM_FIXED_ONE : total * p.initialC;
            if (mat.hasSurfaceC)
                holder.energy = total * mat.surfaceC;
            holder.waterEnergy = holder.waterCapacity() * (holder.energy * 1000 / total) / 1000;
            m_holders.push_back(holder);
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
        if (tank)
            tank->hash(h);
        h.value(m_air);
        h.value(m_airEnergy);
        h.value(m_grid);
        h.value(m_exported);
        h.value(m_boundary);
        for (const auto& b : m_holders)
        {
            h.value(b.water);
            h.value(b.energy);
            h.value(b.waterEnergy);
            h.value(b.store);
        }
    }

    void drain(WorldState& world, Holder& source)
    {
        auto& t = *tank;
        const Amount oldEnergy = t.poolEnergy;
        t.step(source);
        t.hitMm = 0;
        t.caught = 0;
        if (!t.profile.spread || source.index >= world.placedIndices.size())
            return;
        if (t.lastLeak > 0)
        {
            const auto& body = world.objects[world.placedIndices[source.index]];
            const auto& p = t.profile;
            const Vec3 outlet = body.position + Vec3{p.tapX * 0.001f,
                (p.outlet - p.height / 2) * 0.001f, p.tapZ * 0.001f};
            Holder* receiver = nullptr;
            float highest = 0;
            for (auto& b : m_holders)
            {
                if (!b.vessel || b.index == source.index || b.index >= world.placedIndices.size())
                    continue;
                const auto& o = world.objects[world.placedIndices[b.index]];
                // Intersect the vertical jet with the top face in the vessel's own frame.
                const auto& q = o.rotation;
                const Vec3 up{2 * (q.x*q.y - q.w*q.z), 1 - 2 * (q.x*q.x + q.z*q.z),
                              2 * (q.y*q.z + q.w*q.x)};
                if (up.y <= 0)
                    continue;
                const float fall = (dot(outlet - o.position, up) - o.extents.y) / up.y;
                const float y = outlet.y - fall;
                if (fall <= 0 || y <= highest)
                    continue;
                const Vec3 right{1 - 2 * (q.y*q.y + q.z*q.z), 2 * (q.x*q.y + q.w*q.z),
                                 2 * (q.x*q.z - q.w*q.y)};
                const Vec3 front{2 * (q.x*q.z + q.w*q.y), 2 * (q.y*q.z - q.w*q.x),
                                 1 - 2 * (q.x*q.x + q.y*q.y)};
                const Vec3 d = outlet - Vec3{0, fall, 0} - o.position;
                const float x = dot(d, right);
                const float z = dot(d, front);
                if (o.shape == SIM_SHAPE_CYLINDER ? x*x + z*z >= o.extents.x * o.extents.x
                                                  : std::abs(x) >= o.extents.x || std::abs(z) >= o.extents.z)
                    continue;
                highest = y;
                receiver = &b;
            }
            if (receiver)
            {
                t.hitMm = static_cast<Amount>(highest * 1000);
                t.caught = std::min(t.lastLeak, std::max<Amount>(0, receiver->vesselCapacity - receiver->water));
                const Amount carried = t.poolEnergy - oldEnergy;
                const Amount heat = (carried / t.lastLeak) * t.caught +
                                    (carried % t.lastLeak) * t.caught / t.lastLeak;
                receiver->water += t.caught;
                receiver->waterEnergy += heat;
                t.pool -= t.caught;
                t.poolEnergy -= heat;
            }
            t.floor.cells[FloorFilm::width + FloorFilm::width / 2] += t.lastLeak - t.caught;
        }
        if (t.pool && world.steps % t.profile.spread == 0)
            t.floor.spread();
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

        // Heat handed over by contact (a hob under a pan). It comes from outside this system's
        // bodies, so it is booked as boundary input like the grid's. The giver never warms a body
        // past its own limit, so a body hotter than that limit takes nothing.
        for (const ContactHeat& c : world.contactHeat.pending())
        {
            for (auto& b : m_holders)
            {
                if (b.index >= world.placedIds.size() || world.placedIds[b.index] != c.object)
                    continue;
                const Amount room = static_cast<Amount>(c.limitMc) * b.capacity() / 1000 - b.energy;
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
            const Amount smaller = std::min(m_airCapacity, b.capacity());
            // A holder with its own coupling hands over its area times the coefficient per kelvin,
            // never more than half the gap in one step so the two cannot overshoot each other.
            const Amount flow = b.couple > 0
                ? difference * std::min(b.couple, smaller * 500) / 1000000
                : difference * smaller / (1000 * m_scene->exchangeDivisor);
            b.energy -= flow;
            m_airEnergy += flow;
        }

        // A vessel's water takes heat from its metal through the floor, never more than half the
        // gap in one step. Both sides keep the exact integer amount.
        for (auto& b : m_holders)
        {
            if (!b.wet())
                continue;
            const Amount difference = b.temperature() - b.waterTemperature();
            const Amount smaller = std::min(b.capacity(), b.waterCapacity());
            const Amount flow = difference * std::min(b.wall, smaller * 500) / 1000000;
            b.energy -= flow;
            b.waterEnergy += flow;
        }

        // Water in a vessel warms until it reaches the boiling point. Past that its temperature is
        // pinned and the extra energy turns water into vapour, mg by mg. The part of the energy that
        // is not yet a whole mg waits in `store`, so nothing is lost and the water never reads
        // hotter than the boiling point. The vapour carries the water's own heat into the air, so
        // removing water does not change the water's temperature. The metal is not pinned: it stays
        // hotter than the water by what it takes to push the hob's power through the floor.
        for (auto& b : m_holders)
        {
            b.lastEvaporated = 0;
            b.boiling = false;
            if (!b.vessel)
                continue;
            b.waterEnergy += b.store;
            b.store = 0;
            const Amount pin = b.waterCapacity() * m_scene->boilC;
            if (b.water > 0 && b.waterEnergy > pin)
            {
                const Amount available = b.waterEnergy - pin;
                const Amount gone = std::min(b.water, available / m_scene->latent);
                const Amount before = b.waterCapacity();
                b.water -= gone;
                const Amount carried = (before - b.waterCapacity()) * m_scene->boilC;
                b.waterEnergy -= carried + gone * m_scene->latent;
                m_airEnergy += carried;
                m_air += gone;
                b.lastEvaporated = gone;
                b.boiling = true;
                m_trace.evaporated += gone;
            }
            if (b.water > 0)
            {
                const Amount held = b.waterEnergy - b.waterCapacity() * m_scene->boilC;
                if (b.waterEnergy > b.waterCapacity() * m_scene->boilC)
                {
                    b.store = held;
                    b.waterEnergy -= held;
                }
            }
            else
            {
                // Dry: whatever heat the last water still held goes back to the metal.
                b.energy += b.waterEnergy;
                b.waterEnergy = 0;
            }
        }

        Amount demand = 0;
        Amount release = 0;
        for (auto& b : m_holders)
        {
            const auto& mat = material(b);
            // Spread sub-milligram surface exchange over whole ticks without rounding it away.
            const bool idle = tank && b.index == tank->index && world.steps % tank->profile.interval != 0;
            const Amount rate = idle ? 0 : (b.vessel ? b.vesselRate : mat.rateMgPerStep);
            const Amount room = b.vessel ? b.vesselCapacity : mat.capacityMg;
            const Amount limit = saturation(b.surfaceTemperature());
            b.request = 0;
            if (b.boiling)
                continue;
            if (m_air > limit || (!mat.film && !mat.wipes && m_air > limit * m_scene->absorbPermille / 1000))
            {
                const Amount threshold = mat.film || mat.wipes ? limit : limit * m_scene->absorbPermille / 1000;
                const Amount cap = b.vessel ? std::max(b.waterCapacity(), b.capacity()) : b.capacity();
                const Amount heat = b.wet() ? b.waterEnergy : b.energy;
                const Amount thermalRoom = mat.hasSurfaceC ? rate :
                    std::max<Amount>(0, (1000 * cap - heat) / m_scene->latent);
                b.request = std::min({rate, storeRoom<Amount>(b.water, room), m_air - threshold, thermalRoom});
                demand += b.request;
            }
            else if (m_air < limit && b.water > 0)
            {
                const Amount cap = b.wet() ? b.waterCapacity() : b.capacity();
                const Amount heat = b.wet() ? b.waterEnergy : b.energy;
                const Amount available = std::max<Amount>(0, (heat + 100 * cap) / m_scene->latent);
                b.request = -std::min({storeDraw<Amount>(b.water, rate), limit - m_air, available});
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
            const Amount before = b.waterCapacity();
            const Amount warmth = b.waterTemperature();
            b.water += delta;
            m_air -= delta;
            if (mat.hasSurfaceC)
                m_boundary -= delta * m_scene->latent;
            else if (b.vessel)
                b.waterEnergy += delta * m_scene->latent;
            else
                b.energy += delta * m_scene->latent;
            if (b.vessel && delta < 0)
            {
                // Vapour takes the water's own heat with it, so the water does not warm as it loses mass.
                const Amount carried = (before - b.waterCapacity()) * warmth / 1000;
                b.waterEnergy -= carried;
                m_airEnergy += carried;
                b.lastEvaporated -= delta;
            }
            if (delta < 0)
                m_trace.evaporated -= delta;
            else if (mat.film)
                m_trace.condensed += delta;
            else
                m_trace.absorbed += delta;
        }
        if (tank)
        {
            for (const auto& input : world.inputs.pending())
                if (input.kind == InputKind::TankValve)
                    tank->open = !tank->open;
            for (auto& b : m_holders)
                if (b.index == tank->index)
                    drain(world, b);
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
        if (k == "humidity_permille")
        {
            const Amount limit = saturation(m_airEnergy * 1000 / m_airCapacity);
            return limit > 0 ? m_air * 1000 / limit : 0;
        }
        Amount total = m_air, cloth = 0, glass = 0, energy = m_airEnergy + m_air * m_scene->latent;
        for (const auto& b : m_holders)
        {
            const auto& id = m_scene->props[b.index].id;
            if (tank && b.index == tank->index)
            {
                const Amount level = tank->level(b.water, b.vesselCapacity);
                if (k == "tank_um") return level;
                if (k == "tank_pa") return level * 981 / 100000;
                if (k == "tank_oxygen_ug_l") return b.water ? tank->oxygen * 1000000 / b.water : 0;
                if (k == "tank_leak_mg") return tank->lastLeak;
                if (k == "tank_pool_mg") return tank->pool;
                if (k == "tank_hit_mm") return tank->hitMm;
                if (k == "tank_caught_mg") return tank->caught;
                if (k == "tap_x_mm") return tank->profile.tapX;
                if (k == "tap_z_mm") return tank->profile.tapZ;
                if (k == "tap_y_mm") return tank->profile.outlet - tank->profile.height / 2;
                if (k == "film_pitch_mm") return tank->profile.pitch;
                if (k == "floor_cells")
                    return std::count_if(tank->floor.cells.begin(), tank->floor.cells.end(),
                                         [](Amount mg) { return mg > 0; });
                if (k == "tank_open") return tank->open;
                total += tank->pool;
                energy += tank->poolEnergy;
            }
            if (k.starts_with("holder:") && k.substr(7) == id) return b.water;
            if (k.starts_with("evaporated_mg:") && k.substr(14) == id) return b.lastEvaporated;
            if (k.starts_with("boiling:") && k.substr(8) == id) return b.boiling ? 1 : 0;
            if (k.starts_with("temperature_mc:") && k.substr(15) == id) return b.temperature();
            if (k.starts_with("water_mc:") && k.substr(9) == id) return b.wet() ? b.waterTemperature() : INT64_MIN;
            if (material(b).wipes) cloth += b.water;
            if (material(b).film) glass += b.water;
            total += b.water;
            energy += b.energy + b.waterEnergy + b.store;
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

    // Most vapour, in mg, the room's air holds at `mc` (milli-degrees C). The shape of the curve is
    // the saturated-air table in core/humid_tables.hpp, bounded to 0..95 C, the table's last node;
    // `saturation_mg_m3_at_20c` scales it so the scene's own value is what 20 C holds.
    Amount saturation(Amount mc) const
    {
        constexpr Amount kMaxMc = 95000;
        const Amount t = std::clamp<Amount>(mc, 0, kMaxMc);
        const Amount fixedT = t * 65536 / 1000;
        const Amount at20 = humid::satVapourDensity(20 << 16);
        const Amount mgPerM3 = m_scene->saturationAt20 * static_cast<Amount>(humid::satVapourDensity(static_cast<humid::Fixed>(fixedT))) / at20;
        // Volume in thousandths of a cubic metre, split to keep integer precision without overflow.
        const Amount divisor = 1000 * m_scene->airCapacity;
        return (m_airCapacity / divisor) * mgPerM3 + (m_airCapacity % divisor) * mgPerM3 / divisor;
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
    auto m = std::make_unique<Moisture>(*context.world.scene);
    if (!m->configure(context))
    {
        context.world.fault = "aquarium needs one static container";
        return nullptr;
    }
    return m;
}
} // namespace sim

int sim_floor_read(const SimWorld* world, int64_t* cells, size_t count)
{
    if (!world)
        return 0;
    const auto* m = sim::findSystem<sim::Moisture>(world);
    if (!m || !m->tank || !m->tank->profile.spread || !cells || count < m->tank->floor.cells.size())
        return 0;
    const auto& film = m->tank->floor;
    static_assert(sim::FloorFilm::width == SIM_FILM_X && sim::FloorFilm::rows == SIM_FILM_Z);
    std::copy(film.cells.begin(), film.cells.end(), cells);
    return 1;
}

int sim_tank_toggle(SimWorld* world, SimObjectId actor)
{
    auto* m = sim::findSystem<sim::Moisture>(world);
    if (!m || !m->tank || !world->state.fault.empty())
        return 0;
    auto& w = world->state;
    if (actor != SIM_NO_OBJECT)
    {
        const auto* o = w.objects.find(actor);
        if (!o || o->kind != SIM_OBJECT_CHARACTER || m->tank->index >= w.placedIndices.size())
            return 0;
        const auto& target = w.objects[w.placedIndices[m->tank->index]];
        if (sim::length(o->position - target.position) > static_cast<float>(w.scene->reachMm) / 1000.0f)
            return 0;
    }
    w.inputs.push({actor, sim::InputKind::TankValve});
    return 1;
}

int sim_world_spill(SimWorld* world, SimObjectId actor, const SimSpillInput* input)
{
    auto* m = sim::findWritableSystem<sim::Moisture>(world);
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
