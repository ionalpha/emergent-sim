#include "batch.hpp"
#include "scene/aspects.hpp"
#include "sim/particles.h"
#include "world/world.hpp"
#include <algorithm>
#include <string_view>

namespace sim
{
struct Dust
{
    int count;
    float fall, lift, threshold, drag;
};

static bool readDust(scene::AspectRead& in)
{
    scene::Reader r(in.block, in.where, in.error);
    double count{}, fall{}, lift{}, threshold{}, drag{};
    if (r.number("count", 1, 100000, false, count) && count != static_cast<int>(count))
        r.fail("count", "expected integer");
    r.number("settle_m_s", 0, 1, true, fall);
    r.number("lift_m_s", 0, 3, true, lift);
    r.number("threshold_m_s", 0, 5, true, threshold);
    r.number("response", 0, 1, true, drag);
    if (!r.finish())
        return false;
    scene::putAspect(in.bytes, Dust{static_cast<int>(count), static_cast<float>(fall),
        static_cast<float>(lift), static_cast<float>(threshold), static_cast<float>(drag)});
    return true;
}

void registerAspects_particles(scene::AspectRegistry& registry)
{
    scene::AspectInfo info;
    info.name = "dust";
    info.read = &readDust;
    registry.add(info);
}

class Particles final : public System
{
public:
    Dust dust{};
    ParticleBatch batch;
    Vec3 bounds{};
    std::vector<float> heights;
    float edge{};
    std::vector<Vec3> samples;
    std::vector<unsigned char> valid;
    int layers{};

    Vec3 wind(const WorldState& w, Vec3 p)
    {
        if (samples.empty())
            return w.air.sample(p);
        const float pitch = 2 * edge;
        const int x = std::min(static_cast<int>(p.x / pitch), width / 2 - 1);
        const int y = std::min(static_cast<int>(p.y / pitch), layers - 1);
        const int z = std::min(static_cast<int>(p.z / pitch), depth / 2 - 1);
        const auto i = (y * (depth / 2) + z) * (width / 2) + x;
        if (!valid[i])
        {
            samples[i] = w.air.sample({(x + 0.5f) * pitch, (y + 0.5f) * pitch, (z + 0.5f) * pitch});
            valid[i] = 1;
        }
        return samples[i];
    }
    int width{}, depth{};

    float surface(Vec3 p) const
    {
        const int x = std::clamp(static_cast<int>(p.x / edge), 0, width - 1);
        const int z = std::clamp(static_cast<int>(p.z / edge), 0, depth - 1);
        return heights[z * width + x];
    }

    void rebuild(const WorldState& w)
    {
        std::fill(heights.begin(), heights.end(), 0.0f);
        for (std::size_t i = 0; i < w.objects.size(); ++i)
        {
            const auto& o = w.objects[i];
            if (o.kind != SIM_OBJECT_PROP || (o.shape != SIM_SHAPE_BOX && o.shape != SIM_SHAPE_CYLINDER))
                continue;
            const auto a = o.position - o.extents;
            const auto b = o.position + o.extents;
            // Rasterise horizontal support footprints once per tick, independent of particle count.
            for (int z = std::max(0, static_cast<int>(a.z / edge)); z < depth && (z + 0.5f) * edge < b.z; ++z)
                for (int x = std::max(0, static_cast<int>(a.x / edge)); x < width && (x + 0.5f) * edge < b.x; ++x)
                {
                    if ((x + 0.5f) * edge < a.x || (z + 0.5f) * edge < a.z || b.y >= bounds.y)
                        continue;
                    if (o.shape == SIM_SHAPE_CYLINDER)
                    {
                        const float dx = (x + 0.5f) * edge - o.position.x;
                        const float dz = (z + 0.5f) * edge - o.position.z;
                        if (dx * dx + dz * dz > o.extents.x * o.extents.x)
                            continue;
                    }
                    auto& h = heights[z * width + x];
                    h = std::max(h, b.y);
                }
        }
    }

    void step(WorldState& w) override
    {
        if (batch.positions.empty())
            return;
        rebuild(w);
        std::fill(valid.begin(), valid.end(), static_cast<unsigned char>(0));
        batch.advance([&](Vec3& p, Vec3& v, unsigned char& rest)
        {
            const Vec3 flow = wind(w, p);
            const float floor = surface(p);
            if (rest && p.y == floor && dot(flow, flow) < dust.threshold * dust.threshold)
                return;
            if (rest && p.y <= floor)
                v.y = dust.lift;
            rest = 0;
            v += (flow - Vec3{0, dust.fall, 0} - v) * dust.drag;
            Vec3 q = p + v * SIM_STEP_SECONDS;
            q.x = std::clamp(q.x, 0.0f, bounds.x);
            q.z = std::clamp(q.z, 0.0f, bounds.z);
            if (surface(q) > p.y && floor <= p.y)
            {
                q.x = p.x;
                q.z = p.z;
                v.x = v.z = 0;
            }
            q.y = std::min(q.y, bounds.y);
            if (q.y <= surface(q))
            {
                q.y = surface(q);
                v = {};
                rest = 1;
            }
            p = q;
        });
    }

    void hashState(Hasher& h) const override
    {
        h.value(dust.count);
        h.value(dust.fall);
        h.value(dust.lift);
        h.value(dust.threshold);
        h.value(dust.drag);
        for (std::size_t i = 0; i < batch.positions.size(); ++i)
        {
            h.value(batch.positions[i]);
            h.value(batch.velocities[i]);
            h.value(batch.resting[i]);
        }
    }

    bool restoreFrom(const System& src) override
    {
        batch = static_cast<const Particles&>(src).batch;
        return true;
    }

    std::int64_t measure(const char* key) const override
    {
        if (std::string_view(key) == "dust_settled")
            return std::count(batch.resting.begin(), batch.resting.end(), 1);
        return INT64_MIN;
    }
};

std::unique_ptr<System> createSystem_particles(SystemContext& c)
{
    auto s = std::make_unique<Particles>();
    constexpr auto id = scene::aspectId("dust");
    const auto* list = c.scene ? c.scene->placementsWith(id) : nullptr;
    if (!list || list->empty())
        return s;
    const auto& prop = c.scene->props[c.scene->placements[list->front()].prop];
    std::size_t size{};
    const auto* bytes = prop.aspect(id, &size);
    if (list->size() != 1 || !scene::aspectCopy(bytes, size, s->dust))
    {
        c.world.fault = "particles: expected a single dust inventory";
        return nullptr;
    }
    const auto& d = c.desc;
    s->edge = d.cell_size * 0.25f;
    s->width = d.cells_x * 4;
    s->depth = d.cells_z * 4;
    s->bounds = {d.cells_x * d.cell_size, d.cells_y * d.cell_size, d.cells_z * d.cell_size};
    s->heights.resize(static_cast<std::size_t>(s->width) * s->depth);
    s->layers = 2 * d.cells_y;
    const auto cells = static_cast<std::size_t>(s->layers) * (s->width / 2) * (s->depth / 2);
    if (cells < static_cast<std::size_t>(s->dust.count))
    {
        s->samples.resize(cells);
        s->valid.resize(cells);
    }
    s->rebuild(c.world);
    s->batch = ParticleBatch(s->dust.count);
    std::uint32_t seed = 17;
    auto unit = [&]() { seed = seed * 1664525u + 1013904223u; return (seed >> 8) * (1.0f / 16777216); };
    s->batch.advance([&](Vec3& p, Vec3&, unsigned char& rest)
    {
        p = {unit() * s->bounds.x, 0, unit() * s->bounds.z};
        rest = unit() < 0.5f;
        p.y = s->surface(p);
        if (!rest)
            p.y += (s->bounds.y - p.y) * unit();
    });
    return s;
}
} // namespace sim

int sim_particles_read(const SimWorld* world, float* out, int capacity)
{
    const auto* s = sim::findSystem<sim::Particles>(world);
    if (!s)
        return 0;
    const int count = s->dust.count;
    if (!out)
        return count;
    const int n = std::clamp(capacity, 0, count);
    for (int i = 0; i < n; ++i)
    {
        const auto p = s->batch.positions[i];
        *out++ = p.x;
        *out++ = p.y;
        *out++ = p.z;
        *out++ = s->batch.resting[i];
    }
    return n;
}
