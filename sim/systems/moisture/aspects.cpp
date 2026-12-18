#include "scene/aspects.hpp"
#include "aquarium.hpp"
#include "scene/container_aspect.hpp"

#include <cmath>
#include <string>

namespace sim
{
namespace
{
using scene::AspectRead;
using Value = scene::json::Value;

constexpr double kMaxWaterGrams = 1.0e6; // one tonne of water: far above any single container
constexpr double kMaxLength = 1000.0;    // m

// `container`: how much liquid water a prop holds and where it pours from.
//   capacity_g (0, 1e6] g; contents_g [0, capacity_g] g; evaporation_mg_per_step [0, 1e7] mg;
//   opening {at [x, y, z] m within the prop's collision box; direction [x, y, z] non-zero}.
// `body` is read first, so the collision box is known.
bool readTank(AspectRead& in)
{
    scene::Reader r(in.block, in.where, in.error);
    std::int64_t height{}, outlet{}, area{}, exchange{}, initial{}, interval{};
    r.integer("height_mm", 1, 2000, height);
    r.integer("outlet_mm", 1, 2000, outlet);
    r.integer("area_mm2", 1, 1000, area);
    r.integer("exchange_steps", 1, 1000000, exchange);
    r.integer("evaporation_interval_steps", 1, 3600, interval);
    r.integer("initial_ug_l", 0, 30000, initial);
    std::int64_t x{}, z{}, pitch{}, spread{};
    if (r.get("tap_x_mm", false))
    {
        r.integer("tap_x_mm", -2000, 2000, x);
        r.integer("tap_z_mm", 1, 2000, z);
        r.integer("film_pitch_mm", 1, 200, pitch);
        r.integer("spread_steps", 1, 3600, spread);
    }
    if (outlet >= height)
        r.fail("outlet_mm", "must be below rim");
    if (!r.finish())
        return false;
    scene::putAspect(in.bytes, TankProfile{static_cast<int>(height), static_cast<int>(outlet),
        static_cast<int>(area), static_cast<int>(exchange), static_cast<int>(initial), static_cast<int>(interval),
        static_cast<int>(x), static_cast<int>(z), static_cast<int>(pitch), static_cast<int>(spread)});
    return true;
}

bool readContainer(AspectRead& in)
{
    scene::Reader c(in.block, in.where, in.error);
    scene::ContainerAspect out{};
    out.evaporationMgPerStep = 0;
    double d = 0.0;
    double capacity = 0.0;
    if (c.number("capacity_g", 0.0, kMaxWaterGrams, true, capacity))
        out.capacityG = static_cast<float>(capacity);
    if (c.number("contents_g", 0.0, kMaxWaterGrams, false, d))
    {
        if (c.ok() && d > capacity)
            c.fail("contents_g", "is " + std::to_string(d) + ", more than capacity_g (" + std::to_string(capacity) + ")");
        out.contentsG = static_cast<float>(d);
    }
    std::int64_t area = 0;
    if (c.get("exposed_area_cm2", false) && c.integer("exposed_area_cm2", 1, 1000000, area))
        out.exposedAreaCm2 = static_cast<std::int32_t>(area);
    std::int64_t evaporation = 0;
    if (c.get("evaporation_mg_per_step", false) && c.integer("evaporation_mg_per_step", 0, 10000000, evaporation))
        out.evaporationMgPerStep = static_cast<std::int32_t>(evaporation);
    if (const Value* opening = c.get("opening", true))
    {
        scene::Reader o(*opening, in.where + ".opening", in.error);
        double at[3] = {0.0, 0.0, 0.0};
        if (o.vec3("at", -kMaxLength, kMaxLength, false, at))
        {
            const double half[3] = {in.prop.half.x, in.prop.half.y, in.prop.half.z};
            for (int i = 0; i < 3; ++i)
            {
                if (at[i] > half[i] || at[i] < -half[i])
                {
                    o.fail("at", "lies outside the prop's collision box");
                    break;
                }
            }
            for (int i = 0; i < 3; ++i)
                out.openingAt[i] = static_cast<float>(at[i]);
        }
        double dir[3] = {0.0, 0.0, 0.0};
        if (o.vec3("direction", -1000.0, 1000.0, false, dir))
        {
            const double length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            if (!(length > 1e-6))
                o.fail("direction", "must not be the zero vector");
            else
                for (int i = 0; i < 3; ++i)
                    out.openingDir[i] = static_cast<float>(dir[i] / length);
        }
        o.finish();
    }
    if (!c.finish())
        return false;
    scene::putAspect(in.bytes, out);
    return true;
}
} // namespace

void registerAspects_moisture(scene::AspectRegistry& registry)
{
    scene::AspectInfo container;
    container.name = "container";
    container.read = &readContainer;
    registry.add(container);
    scene::AspectInfo tank;
    tank.name = "aquarium";
    tank.read = &readTank;
    registry.add(tank);
}
} // namespace sim
