#include "scene/aspects.hpp"

namespace sim::scene
{
namespace
{
using Value = json::Value;

// `light`: how the host lights a prop. The block is checked so a typo is refused, then dropped: the
// simulation never reads it, it is not hashed, and a host reads it from the prop file itself.
bool readLight(AspectRead& in)
{
    Reader l(in.block, in.where, in.error);
    double rgb[3] = {0.0, 0.0, 0.0};
    l.vec3("colour", 0.0, 1.0, false, rgb);
    double d = 0.0;
    l.number("energy", 0.0, 100.0, false, d);
    l.number("range", 0.0, kMaxLength, true, d);
    if (const Value* v = l.get("offset", false))
    {
        if (v->type != Value::Type::Array || v->items.size() != 3)
            l.fail("offset", "must be an array of three numbers");
        else
            for (std::size_t i = 0; i < 3; ++i)
                if (!l.numberFrom("offset[" + std::to_string(i) + "]", v->items[i], -kMaxLength, kMaxLength, false, d))
                    break;
    }
    if (const Value* v = l.get("follows_temperature", false))
        if (v->type != Value::Type::Bool)
            l.fail("follows_temperature", "must be true or false");
    return l.finish();
}
} // namespace

void registerHostAspects(AspectRegistry& registry)
{
    registry.beginOwner("host", {"light"});
    AspectInfo light;
    light.name = "light";
    light.hostOnly = true;
    light.read = &readLight;
    registry.add(light);
    registry.endOwner();
}
} // namespace sim::scene
