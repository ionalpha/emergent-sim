#include "heater_aspect.hpp"

#include "scene/aspects.hpp"
#include "sim/heat.h"
#include "sim/sim.h"

#include <cmath>
#include <cstring>
#include <string>

namespace sim
{
namespace
{
using scene::AspectPlace;
using scene::AspectRead;
using Value = scene::json::Value;

// `heater`: watts, where they go, and optionally a switch and a temperature limit.
//   power_w (0, 100000] W; warms "air" or "resting"; max_c [-100, 1000] (optional);
//   switch {reach_m (0, 100] m} (optional: present means a character switches it);
//   contact_m (0, 1] m, required for resting and refused for air. Static props only.
bool readHeater(AspectRead& in)
{
    scene::Reader h(in.block, in.where, in.error);
    HeaterAspect out;
    std::memset(&out, 0, sizeof out);
    double d = 0.0;
    if (h.number("power_w", 0.0, 100000.0, true, d))
        out.powerW = static_cast<float>(d);
    std::string warms;
    if (h.text("warms", warms))
    {
        if (warms == "air")
            out.warms = kHeaterWarmsAir;
        else if (warms == "resting")
            out.warms = kHeaterWarmsResting;
        else
            h.fail("warms", "must be air or resting");
    }
    if (const Value* v = h.get("max_c", false))
    {
        if (h.numberFrom("max_c", *v, -100.0, 1000.0, false, d))
        {
            out.maxC = static_cast<float>(d);
            out.hasMaxC = 1;
        }
    }
    if (const Value* sw = h.get("switch", false))
    {
        scene::Reader s(*sw, in.where + ".switch", in.error);
        if (s.number("reach_m", 0.0, 100.0, true, d))
            out.reachM = static_cast<float>(d);
        s.finish();
        out.switched = 1;
    }
    if (const Value* v = h.get("contact_m", false))
    {
        if (out.warms != kHeaterWarmsResting)
            h.fail("contact_m", "applies to a heater that warms resting objects");
        else if (h.numberFrom("contact_m", *v, 0.0, 1.0, true, d))
            out.contactM = static_cast<float>(d);
    }
    else if (out.warms == kHeaterWarmsResting && h.ok())
        h.fail("contact_m", "is missing");
    if (!h.finish())
        return false;
    if (!in.prop.isStatic)
    {
        in.error = in.where + ": applies to static props only";
        return false;
    }
    scene::putAspect(in.bytes, out);
    return true;
}

// The one heater that warms the air becomes the heat system's source: the grid cell that holds
// its centre, and its watts as degrees per step in a cell this size.
bool placeHeater(AspectPlace& in)
{
    HeaterAspect heater;
    if (!scene::aspectCopy(in.data, in.size, heater))
    {
        in.error = in.where + ": the heater block is malformed";
        return false;
    }
    if (heater.warms != kHeaterWarmsAir)
        return true;
    scene::Scene& scene = in.scene;
    if (scene.airHeater >= 0)
    {
        in.error = in.where + ": a second heater that warms the air; the heat system takes one";
        return false;
    }
    const double cell = static_cast<double>(scene.cellSize);
    const double cx = in.at[0] / cell;
    const double cy = in.at[1] / cell;
    const double cz = in.at[2] / cell;
    if (!(cx >= 0.0 && cx < scene.cellsX && cy >= 0.0 && cy < scene.cellsY && cz >= 0.0 && cz < scene.cellsZ))
    {
        in.error = in.where + ".at: a heater that warms the air must sit inside the grid";
        return false;
    }
    // Watts into degrees per step in the cell that holds the centre: W * 1000 mJ/J / 60 steps/s,
    // over the heat the cell holds per degree.
    const double perDegreeMj = cell * cell * cell * SIM_AIR_HEAT_CAPACITY_MJ_PER_M3_K;
    const double degrees = static_cast<double>(heater.powerW) * 1000.0 / 60.0 / perDegreeMj;
    if (!(degrees <= 100.0))
    {
        in.error = in.where + ".prop: heater '" + in.prop.id + "' adds " + std::to_string(degrees) +
                   " degrees per step to a cell this size; the most is 100";
        return false;
    }
    scene.sourceX = static_cast<std::int32_t>(cx);
    scene.sourceY = static_cast<std::int32_t>(cy);
    scene.sourceZ = static_cast<std::int32_t>(cz);
    scene.sourceAmount = static_cast<std::int32_t>(std::llround(degrees * 65536.0));
    scene.airHeater = static_cast<std::int32_t>(in.slot);
    scene.airHeaterSwitched = heater.switched != 0;
    if (heater.hasMaxC)
        scene.airHeaterMaxC = heater.maxC;
    return true;
}
} // namespace

void registerAspects_heater(scene::AspectRegistry& registry)
{
    scene::AspectInfo heater;
    heater.name = "heater";
    heater.read = &readHeater;
    heater.place = &placeHeater;
    registry.add(heater);
}
} // namespace sim
