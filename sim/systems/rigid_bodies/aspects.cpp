#include "scene/aspects.hpp"

#include <cmath>

namespace sim
{
namespace
{
using scene::AspectRead;
using Value = scene::json::Value;

// `body`: the collision shape and how the body moves. Every prop carries one.
//   static (bool), continuous (bool, dynamic only), collision (exactly one box or cylinder, half extents in
//   (0, 100] m), convex_radius (0..100 m, at most the smallest half extent).
bool readBody(AspectRead& in)
{
    scene::Reader r(in.block, in.where, in.error);
    scene::Prop& prop = in.prop;
    r.boolean("static", prop.isStatic);
    r.boolean("continuous", prop.continuous);
    if (r.ok() && prop.isStatic && prop.continuous)
        r.fail("continuous", "applies to dynamic props only");

    if (const Value* collision = r.get("collision", true))
    {
        if (collision->type != Value::Type::Array || collision->items.size() != 1)
        {
            r.fail("collision", "must hold exactly one box or cylinder (compound shapes are not supported yet)");
        }
        else
        {
            scene::Reader shape(collision->items[0], in.where + ".collision[0]", in.error);
            if (const Value* cylinder = shape.get("cylinder", false))
            {
                scene::Reader c(*cylinder, in.where + ".collision[0].cylinder", in.error);
                double radius{}, halfHeight{};
                if (c.number("radius", 0.0, 100.0, true, radius) &&
                    c.number("half_height", 0.0, 100.0, true, halfHeight))
                {
                    prop.shape = SIM_SHAPE_CYLINDER;
                    prop.half = {float(radius), float(halfHeight), float(radius)};
                }
                c.finish();
            }
            else if (const Value* box = shape.get("box", true))
            {
                scene::Reader b(*box, in.where + ".collision[0].box", in.error);
                double half[3] = {0.0, 0.0, 0.0};
                if (b.vec3("half", 0.0, 100.0, true, half))
                    prop.half = {static_cast<float>(half[0]), static_cast<float>(half[1]), static_cast<float>(half[2])};
                b.finish();
            }
            shape.finish();
        }
    }
    double d = 0.0;
    if (r.number("convex_radius", 0.0, 100.0, false, d))
    {
        prop.convexRadius = static_cast<float>(d);
        const Vec3& h = prop.half;
        const float smallest = std::fmin(h.x, std::fmin(h.y, h.z));
        if (r.ok() && prop.convexRadius > smallest)
            r.fail("convex_radius", "is larger than the smallest half extent of the shape");
    }
    return r.finish();
}
} // namespace

void registerAspects_rigid_bodies(scene::AspectRegistry& registry)
{
    scene::AspectInfo body;
    body.name = "body";
    body.required = true;
    body.read = &readBody;
    registry.add(body);
}
} // namespace sim
