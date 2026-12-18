#include "scene/json.hpp"
#include "scene/scene.hpp"
#include "sim/heat.h"
#include "sim/scene.h"

#include <cmath>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// Turns content files into a Scene. Every value is checked against the range its format README
// documents. A value outside it, a wrong type or a key the format does not know is an error
// naming the file and field; nothing is clamped or ignored, because a silently corrected value
// would differ from what the author wrote and from what a peer with other data computed.
namespace sim::scene
{
namespace
{
using json::Value;

constexpr std::size_t kMaxPlacements = 4096;
constexpr std::size_t kMaxChains = 16;
constexpr std::int64_t kMaxChainLinks = 64;
constexpr std::int32_t kMaxHeatDivisor = 1 << 20;
constexpr double kMaxLength = 1000.0;     // metres: any position or size
constexpr double kMaxWaterGrams = 1.0e6;  // one tonne of water: far above any single container
constexpr double kMaxText = 512.0;        // characters in a source or licence line

std::int32_t toFixed(double degrees)
{
    const double scaled = degrees * static_cast<double>(SIM_FIXED_ONE);
    return static_cast<std::int32_t>(scaled < 0.0 ? scaled - 0.5 : scaled + 0.5);
}

bool validId(const std::string& id)
{
    if (id.empty() || id.size() > 64 || !(id[0] >= 'a' && id[0] <= 'z'))
        return false;
    for (char c : id)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
    return true;
}

// Reads the members of one JSON object, remembering which were asked for so finish() can refuse
// the rest.
class Reader
{
public:
    Reader(const Value& value, std::string where, std::string& error) : m_value(value), m_where(std::move(where)), m_error(error)
    {
        if (value.type != Value::Type::Object)
            fail("", "must be an object");
        else
            m_used.assign(value.keys.size(), false);
    }

    bool ok() const { return m_error.empty(); }

    bool fail(const std::string& key, const std::string& what)
    {
        if (m_error.empty())
            m_error = m_where + (key.empty() ? "" : "." + key) + ": " + what;
        return false;
    }

    const Value* get(const std::string& key, bool required)
    {
        if (!ok())
            return nullptr;
        for (std::size_t i = 0; i < m_value.keys.size(); ++i)
        {
            if (m_value.keys[i] == key)
            {
                m_used[i] = true;
                return &m_value.values[i];
            }
        }
        if (required)
            fail(key, "is missing");
        return nullptr;
    }

    // A finite number in [lo, hi]; `loOpen` makes the lower bound exclusive.
    bool number(const std::string& key, double lo, double hi, bool loOpen, double& out, bool required = true)
    {
        const Value* v = get(key, required);
        if (!v)
            return !required && ok();
        return numberFrom(key, *v, lo, hi, loOpen, out);
    }

    bool numberFrom(const std::string& key, const Value& v, double lo, double hi, bool loOpen, double& out)
    {
        if (v.type != Value::Type::Number)
            return fail(key, "must be a number");
        if (v.number > hi || v.number < lo || (loOpen && v.number == lo))
            return fail(key, "is " + std::to_string(v.number) + ", outside " + (loOpen ? "(" : "[") + std::to_string(lo) + ", " +
                                 std::to_string(hi) + "]");
        out = v.number;
        return true;
    }

    bool integer(const std::string& key, std::int64_t lo, std::int64_t hi, std::int64_t& out)
    {
        double d = 0.0;
        if (!number(key, static_cast<double>(lo), static_cast<double>(hi), false, d))
            return false;
        const auto i = static_cast<std::int64_t>(d);
        if (static_cast<double>(i) != d)
            return fail(key, "must be a whole number");
        out = i;
        return true;
    }

    bool text(const std::string& key, std::string& out, bool required = true)
    {
        const Value* v = get(key, required);
        if (!v)
            return !required && ok();
        if (v->type != Value::Type::String)
            return fail(key, "must be a string");
        if (v->string.empty() || static_cast<double>(v->string.size()) > kMaxText)
            return fail(key, "must be 1 to 512 characters");
        out = v->string;
        return true;
    }

    bool boolean(const std::string& key, bool& out)
    {
        const Value* v = get(key, true);
        if (!v)
            return false;
        if (v->type != Value::Type::Bool)
            return fail(key, "must be true or false");
        out = v->boolean;
        return true;
    }

    // Three numbers in [lo, hi].
    bool vec3(const std::string& key, double lo, double hi, bool loOpen, double out[3])
    {
        const Value* v = get(key, true);
        if (!v)
            return false;
        if (v->type != Value::Type::Array || v->items.size() != 3)
            return fail(key, "must be an array of three numbers");
        for (std::size_t i = 0; i < 3; ++i)
            if (!numberFrom(key + "[" + std::to_string(i) + "]", v->items[i], lo, hi, loOpen, out[i]))
                return false;
        return true;
    }

    // Keys that are not simulation data but are legal in the file: a display name, tags for
    // searching and the host's visual half. Only their type is checked.
    bool passThrough()
    {
        if (!ok())
            return false;
        const Value* name = get("name", false);
        if (name && name->type != Value::Type::String)
            return fail("name", "must be a string");
        const Value* tags = get("tags", false);
        if (tags)
        {
            if (tags->type != Value::Type::Array)
                return fail("tags", "must be an array of strings");
            for (const Value& t : tags->items)
                if (t.type != Value::Type::String)
                    return fail("tags", "must be an array of strings");
        }
        const Value* visual = get("visual", false);
        if (visual && visual->type != Value::Type::Object)
            return fail("visual", "must be an object");
        return true;
    }

    // Refuses any key nobody asked for. Call last.
    bool finish()
    {
        if (!ok())
            return false;
        for (std::size_t i = 0; i < m_used.size(); ++i)
            if (!m_used[i])
                return fail(m_value.keys[i], "is not a key this format has");
        return true;
    }

private:
    const Value& m_value;
    std::string m_where;
    std::string& m_error;
    std::vector<bool> m_used;
};

struct Entry
{
    std::string id;
    Value value;
};

bool readFile(const File& file, std::size_t index, std::vector<Entry>& into, std::string& error)
{
    const std::string label = "content file " + std::to_string(index);
    Value value;
    std::string parseError;
    if (!json::parse(file.text, value, parseError))
    {
        error = label + ": " + parseError;
        return false;
    }
    const Value* id = value.type == Value::Type::Object ? value.find("id") : nullptr;
    if (!id || id->type != Value::Type::String || !validId(id->string))
    {
        error = label + ": needs a top-level \"id\" of lowercase letters, digits and underscores, starting with a letter";
        return false;
    }
    for (const Entry& e : into)
    {
        if (e.id == id->string)
        {
            error = label + ": the id '" + id->string + "' is used twice";
            return false;
        }
    }
    into.push_back({id->string, std::move(value)});
    return true;
}

bool readMaterial(const Entry& entry, Material& out, std::string& error)
{
    Reader r(entry.value, "material " + entry.id, error);
    r.get("id", true);
    r.passThrough();
    out.id = entry.id;
    r.text("source", out.source);
    r.text("licence", out.licence);
    const Value* physical = r.get("physical", true);
    if (!physical)
        return false;
    Reader p(*physical, "material " + entry.id + ".physical", error);
    double d = 0.0;
    if (p.number("density", 0.0, 30000.0, true, d))
        out.density = static_cast<float>(d);
    if (p.number("friction", 0.0, 10.0, false, d))
        out.friction = static_cast<float>(d);
    if (p.number("restitution", 0.0, 1.0, false, d))
        out.restitution = static_cast<float>(d);
    struct Optional
    {
        const char* key;
        double hi;
        std::optional<float>* into;
    };
    const Optional optionals[] = {{"conductivity", 1000.0, &out.conductivity},
                                  {"specific_heat", 20000.0, &out.specificHeat},
                                  {"ignition_temperature", 5000.0, &out.ignitionTemperature},
                                  {"air_coupling", 1000.0, &out.airCoupling}};
    for (const Optional& o : optionals)
        if (p.number(o.key, 0.0, o.hi, true, d, false) && p.ok() && static_cast<bool>(p.get(o.key, false)))
            *o.into = static_cast<float>(d);
    if (const Value* water = p.get("water", false))
    {
        Reader w(*water, "material " + entry.id + ".physical.water", error);
        if (w.number("capacity", 0.0, 10.0, false, d))
            out.waterCapacity = static_cast<float>(d);
        if (w.number("release_rate", 0.0, 100.0, false, d))
            out.waterReleaseRate = static_cast<float>(d);
        w.finish();
    }
    p.finish();
    r.finish();
    return error.empty();
}

SimObjectKind kindFromName(const std::string& name, bool& ok)
{
    ok = true;
    if (name == "radiator")
        return SIM_OBJECT_RADIATOR;
    if (name == "towel")
        return SIM_OBJECT_TOWEL;
    if (name == "photograph")
        return SIM_OBJECT_PHOTOGRAPH;
    if (name == "crate")
        return SIM_OBJECT_CRATE;
    if (name == "prop")
        return SIM_OBJECT_PROP;
    if (name == "lamp")
        return SIM_OBJECT_LAMP;
    ok = false;
    return SIM_OBJECT_PROP;
}

// A prop with its material still named; the scene resolves the name to an index.
struct RawProp
{
    Prop prop;
    std::string material;
    const std::string& id() const { return prop.id; }
};

inline const std::string& idOf(const Material& m) { return m.id; }
inline const std::string& idOf(const RawProp& p) { return p.id(); }

// The "container" block of a prop: how much liquid water it holds and where it pours from.
void readContainer(const Value& value, const std::string& propId, Prop& prop, std::string& error)
{
    const std::string where = "prop " + propId + ".container";
    Reader c(value, where, error);
    Container out;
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
    if (c.get("evaporation_mg_per_step", false))
    {
        std::int64_t evaporation = 0;
        if (c.integer("evaporation_mg_per_step", 0, 10000000, evaporation))
            out.evaporationMgPerStep = static_cast<std::int32_t>(evaporation);
    }
    if (const Value* opening = c.get("opening", true))
    {
        Reader o(*opening, where + ".opening", error);
        double at[3] = {0.0, 0.0, 0.0};
        if (o.vec3("at", -kMaxLength, kMaxLength, false, at))
        {
            // The opening is part of the prop, so it lies within the prop's collision box.
            const double half[3] = {prop.half.x, prop.half.y, prop.half.z};
            for (int i = 0; i < 3; ++i)
            {
                if (at[i] > half[i] || at[i] < -half[i])
                {
                    o.fail("at", "lies outside the prop's collision box");
                    break;
                }
            }
            out.openingAt = {static_cast<float>(at[0]), static_cast<float>(at[1]), static_cast<float>(at[2])};
        }
        double dir[3] = {0.0, 0.0, 0.0};
        if (o.vec3("direction", -1000.0, 1000.0, false, dir))
        {
            const double length = std::sqrt(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
            if (!(length > 1e-6))
                o.fail("direction", "must not be the zero vector");
            else
                out.openingDir = {static_cast<float>(dir[0] / length), static_cast<float>(dir[1] / length),
                                  static_cast<float>(dir[2] / length)};
        }
        o.finish();
    }
    c.finish();
    if (error.empty())
        prop.container = out;
}

// The `heater` block: watts, where they go, and optionally a switch and a temperature limit.
void readHeater(const Value& value, const std::string& propId, Prop& prop, std::string& error)
{
    Reader h(value, "prop " + propId + ".heater", error);
    Heater out;
    double d = 0.0;
    if (h.number("power_w", 0.0, 100000.0, true, d))
        out.powerW = static_cast<float>(d);
    std::string warms;
    if (h.text("warms", warms))
    {
        if (warms == "air")
            out.warms = Heater::Warms::Air;
        else if (warms == "resting")
            out.warms = Heater::Warms::Resting;
        else
            h.fail("warms", "must be air or resting");
    }
    if (const Value* v = h.get("max_c", false))
        if (h.numberFrom("max_c", *v, -100.0, 1000.0, false, d))
            out.maxC = static_cast<float>(d);
    if (const Value* sw = h.get("switch", false))
    {
        Reader s(*sw, "prop " + propId + ".heater.switch", error);
        if (s.number("reach_m", 0.0, 100.0, true, d))
            out.reachM = static_cast<float>(d);
        s.finish();
        out.switched = true;
    }
    if (const Value* v = h.get("contact_m", false))
    {
        if (out.warms != Heater::Warms::Resting)
            h.fail("contact_m", "applies to a heater that warms resting objects");
        else if (h.numberFrom("contact_m", *v, 0.0, 1.0, true, d))
            out.contactM = static_cast<float>(d);
    }
    else if (out.warms == Heater::Warms::Resting && h.ok())
        h.fail("contact_m", "is missing");
    h.finish();
    if (!error.empty())
        return;
    if (!prop.isStatic)
    {
        error = "prop " + propId + ".heater: applies to static props only";
        return;
    }
    prop.heater = out;
}

// The `light` block: how the host lights the prop. Nothing in the simulation reads it.
void readLight(const Value& value, const std::string& propId, Prop& prop, std::string& error)
{
    Reader l(value, "prop " + propId + ".light", error);
    Light out;
    double rgb[3] = {0.0, 0.0, 0.0};
    if (l.vec3("colour", 0.0, 1.0, false, rgb))
    {
        for (int i = 0; i < 3; ++i)
            out.colour[i] = static_cast<float>(rgb[i]);
    }
    double d = 0.0;
    if (l.number("energy", 0.0, 100.0, false, d))
        out.energy = static_cast<float>(d);
    if (l.number("range", 0.0, kMaxLength, true, d))
        out.range = static_cast<float>(d);
    if (const Value* v = l.get("offset", false))
    {
        if (v->type != Value::Type::Array || v->items.size() != 3)
            l.fail("offset", "must be an array of three numbers");
        else
        {
            double o[3] = {0.0, 0.0, 0.0};
            bool good = true;
            for (std::size_t i = 0; i < 3 && good; ++i)
                good = l.numberFrom("offset[" + std::to_string(i) + "]", v->items[i], -kMaxLength, kMaxLength, false, o[i]);
            if (good)
                out.offset = {static_cast<float>(o[0]), static_cast<float>(o[1]), static_cast<float>(o[2])};
        }
    }
    if (const Value* v = l.get("follows_temperature", false))
    {
        if (v->type != Value::Type::Bool)
            l.fail("follows_temperature", "must be true or false");
        else
            out.followsTemperature = v->boolean;
    }
    l.finish();
    if (error.empty())
        prop.light = out;
}

bool readProp(const Entry& entry, RawProp& out, std::string& error)
{
    Reader r(entry.value, "prop " + entry.id, error);
    r.get("id", true);
    r.passThrough();
    out.prop.id = entry.id;
    std::string kind;
    if (r.text("kind", kind))
    {
        bool known = false;
        out.prop.kind = kindFromName(kind, known);
        if (!known)
            r.fail("kind", "must be radiator, towel, photograph, crate, lamp or prop");
    }
    r.text("material", out.material);
    r.boolean("static", out.prop.isStatic);
    r.boolean("continuous", out.prop.continuous);
    if (r.ok() && out.prop.isStatic && out.prop.continuous)
        r.fail("continuous", "applies to dynamic props only");

    if (const Value* collision = r.get("collision", true))
    {
        if (collision->type != Value::Type::Array || collision->items.size() != 1)
        {
            r.fail("collision", "must hold exactly one box (compound shapes are not supported yet)");
        }
        else
        {
            Reader shape(collision->items[0], "prop " + entry.id + ".collision[0]", error);
            if (const Value* box = shape.get("box", true))
            {
                Reader b(*box, "prop " + entry.id + ".collision[0].box", error);
                double half[3] = {0.0, 0.0, 0.0};
                if (b.vec3("half", 0.0, 100.0, true, half))
                    out.prop.half = {static_cast<float>(half[0]), static_cast<float>(half[1]), static_cast<float>(half[2])};
                b.finish();
            }
            shape.finish();
        }
    }
    double d = 0.0;
    if (r.number("convex_radius", 0.0, 100.0, false, d))
    {
        out.prop.convexRadius = static_cast<float>(d);
        const Vec3& h = out.prop.half;
        const float smallest = std::fmin(h.x, std::fmin(h.y, h.z));
        if (r.ok() && out.prop.convexRadius > smallest)
            r.fail("convex_radius", "is larger than the smallest half extent of the box");
    }
    if (const Value* container = r.get("container", false))
        readContainer(*container, entry.id, out.prop, error);
    if (const Value* heater = r.get("heater", false))
        readHeater(*heater, entry.id, out.prop, error);
    if (const Value* light = r.get("light", false))
        readLight(*light, entry.id, out.prop, error);
    r.finish();
    return error.empty();
}

// Index of `id` in `entries`' parsed counterparts, or -1.
template <typename T>
int indexOfId(const std::vector<T>& items, const std::string& id)
{
    for (std::size_t i = 0; i < items.size(); ++i)
        if (idOf(items[i]) == id)
            return static_cast<int>(i);
    return -1;
}

struct Library
{
    std::vector<Material> materials;
    std::vector<RawProp> props;
};

// Adds `id` to the scene's own list the first time it is used.
std::uint32_t useMaterial(const Library& lib, Scene& scene, int libraryIndex)
{
    const Material& m = lib.materials[static_cast<std::size_t>(libraryIndex)];
    for (std::size_t i = 0; i < scene.materials.size(); ++i)
        if (scene.materials[i].id == m.id)
            return static_cast<std::uint32_t>(i);
    scene.materials.push_back(m);
    return static_cast<std::uint32_t>(scene.materials.size() - 1);
}

// One "chains" entry: a lamp hung from a point on a chain of links.
bool readChain(const Value& value, const std::string& where, const Library& lib, Scene& scene, std::string& error)
{
    Reader c(value, where, error);
    Chain chain;
    double d = 0.0;
    std::int64_t n = 0;
    double anchor[3] = {0.0, 0.0, 0.0};
    if (c.vec3("anchor", 0.0, kMaxLength, false, anchor))
    {
        const double extent[3] = {scene.cellsX * static_cast<double>(scene.cellSize),
                                  scene.cellsY * static_cast<double>(scene.cellSize),
                                  scene.cellsZ * static_cast<double>(scene.cellSize)};
        for (int i = 0; i < 3; ++i)
            if (anchor[i] > extent[i])
                c.fail("anchor", "lies outside the room's grid");
        chain.anchor = {static_cast<float>(anchor[0]), static_cast<float>(anchor[1]), static_cast<float>(anchor[2])};
    }
    if (c.integer("links", 1, kMaxChainLinks, n))
        chain.links = static_cast<std::uint32_t>(n);
    if (c.number("link_length", 0.0, 10.0, true, d))
        chain.linkLength = static_cast<float>(d);
    if (c.number("link_half_width", 0.0, 1.0, true, d))
    {
        if (c.ok() && d > chain.linkLength * 0.5)
            c.fail("link_half_width", "is more than half of link_length");
        chain.linkHalfWidth = static_cast<float>(d);
    }
    if (c.number("link_mass", 0.0, 100.0, true, d))
        chain.linkMass = static_cast<float>(d);
    std::string materialId;
    std::string lampId;
    std::string joint;
    c.text("link_material", materialId);
    c.text("lamp", lampId);
    c.text("joint", joint);
    if (c.ok() && joint != "point" && joint != "swing_twist")
        c.fail("joint", "must be point or swing_twist");
    chain.swingTwist = joint == "swing_twist";
    if (c.number("swing_limit", 0.0, 1.5, false, d, chain.swingTwist))
        chain.swingLimit = static_cast<float>(d);
    if (c.ok() && chain.swingTwist && !(chain.swingLimit > 0.0f))
        c.fail("swing_limit", "must be above 0 for a swing_twist joint");
    if (c.ok() && !chain.swingTwist && c.get("swing_limit", false))
        c.fail("swing_limit", "applies to swing_twist joints only");
    if (c.number("damping", 0.0, 10.0, false, d))
        chain.damping = static_cast<float>(d);
    c.finish();
    if (!c.ok())
        return false;

    const int mi = indexOfId(lib.materials, materialId);
    if (mi < 0)
        return c.fail("link_material", "names no material: '" + materialId + "'");
    chain.linkMaterial = useMaterial(lib, scene, mi);
    const int pi = indexOfId(lib.props, lampId);
    if (pi < 0)
        return c.fail("lamp", "names no prop: '" + lampId + "'");
    const RawProp& raw = lib.props[static_cast<std::size_t>(pi)];
    if (raw.prop.isStatic)
        return c.fail("lamp", "names a static prop; a hanging lamp must move");
    std::uint32_t propIndex = 0;
    bool found = false;
    for (std::size_t k = 0; k < scene.props.size(); ++k)
    {
        if (scene.props[k].id == raw.prop.id)
        {
            propIndex = static_cast<std::uint32_t>(k);
            found = true;
        }
    }
    if (!found)
    {
        const int pm = indexOfId(lib.materials, raw.material);
        if (pm < 0)
            return c.fail("lamp", "prop '" + raw.prop.id + "' names no material: '" + raw.material + "'");
        Prop prop = raw.prop;
        prop.material = useMaterial(lib, scene, pm);
        scene.props.push_back(prop);
        propIndex = static_cast<std::uint32_t>(scene.props.size() - 1);
    }
    chain.lamp = propIndex;
    // The lamp hangs with its top at the last joint; it must clear the floor.
    const double lampBottom = anchor[1] - static_cast<double>(chain.links) * static_cast<double>(chain.linkLength) -
                              2.0 * static_cast<double>(scene.props[propIndex].half.y);
    if (!(lampBottom > 0.0))
        return c.fail("links", "chain and lamp hang below the floor");
    scene.chains.push_back(chain);
    return true;
}

bool resolveScene(const Entry& entry, const Library& lib, Scene& scene, std::string& error)
{
    const std::string where = "scene " + entry.id;
    Reader r(entry.value, where, error);
    r.get("id", true);
    r.passThrough();
    scene.id = entry.id;
    double d = 0.0;
    std::int64_t n = 0;

    if (const Value* grid = r.get("grid", true))
    {
        Reader g(*grid, where + ".grid", error);
        if (const Value* cells = g.get("cells", true))
        {
            if (cells->type != Value::Type::Array || cells->items.size() != 3)
            {
                g.fail("cells", "must be an array of three whole numbers");
            }
            else
            {
                std::int32_t* targets[3] = {&scene.cellsX, &scene.cellsY, &scene.cellsZ};
                for (std::size_t i = 0; i < 3; ++i)
                {
                    if (g.numberFrom("cells[" + std::to_string(i) + "]", cells->items[i], 1.0, kMaxCellsPerAxis, false, d) &&
                        static_cast<double>(static_cast<std::int32_t>(d)) == d)
                        *targets[i] = static_cast<std::int32_t>(d);
                    else
                        g.fail("cells", "must be whole numbers from 1 to 512");
                }
            }
        }
        if (g.number("cell_size", 0.0, 100.0, true, d))
            scene.cellSize = static_cast<float>(d);
        g.finish();
    }
    if (const Value* heat = r.get("heat", true))
    {
        Reader h(*heat, where + ".heat", error);
        if (h.number("ambient", -273.15, 5000.0, false, d))
            scene.ambientHeat = toFixed(d);
        if (h.integer("conductivity", 0, SIM_HEAT_MAX_CONDUCTIVITY, n))
            scene.conductivity = static_cast<std::int32_t>(n);
        if (h.integer("divisor", 1, kMaxHeatDivisor, n))
            scene.divisor = static_cast<std::int32_t>(n);
        if (h.ok() && scene.divisor <= 6 * scene.conductivity)
            h.fail("divisor", "must be more than 6 times the conductivity or the heat kernel is unstable");
        h.finish();
    }
    if (const Value* air = r.get("air", false))
    {
        Reader a(*air, where + ".air", error);
        if (a.integer("exchange_divisor", 2, 1000, n))
            scene.exchangeDivisor = static_cast<std::int32_t>(n);
        a.finish();
    }
    std::string foreignMaterial;
    if (const Value* physics = r.get("physics", true))
    {
        Reader p(*physics, where + ".physics", error);
        double g[3] = {0.0, 0.0, 0.0};
        if (p.vec3("gravity", -static_cast<double>(kMaxGravity), static_cast<double>(kMaxGravity), false, g))
            for (std::size_t i = 0; i < 3; ++i)
                scene.gravity[i] = static_cast<float>(g[i]);
        p.text("foreign_material", foreignMaterial);
        p.finish();
    }
    std::string shellMaterial;
    double shellThickness = 0.0;
    double shellRadius = 0.0;
    bool hasShell = false;
    if (const Value* shell = r.get("shell", false))
    {
        Reader s(*shell, where + ".shell", error);
        hasShell = true;
        s.text("material", shellMaterial);
        s.number("thickness", 0.0, 10.0, true, shellThickness);
        s.number("convex_radius", 0.0, 10.0, false, shellRadius);
        s.finish();
    }
    if (!r.ok())
        return false;

    // The first use of each material and prop fixes its index, so extra files change nothing.
    if (hasShell)
    {
        const int m = indexOfId(lib.materials, shellMaterial);
        if (m < 0)
            return r.fail("shell.material", "names no material: '" + shellMaterial + "'");
        const float wall = static_cast<float>(shellThickness);
        const float width = static_cast<float>(scene.cellsX) * scene.cellSize;
        const float height = static_cast<float>(scene.cellsY) * scene.cellSize;
        const float depth = static_cast<float>(scene.cellsZ) * scene.cellSize;
        const float smallest = std::fmin(std::fmin(wall, width * 0.5f), std::fmin(height * 0.5f, depth * 0.5f));
        if (static_cast<float>(shellRadius) > smallest)
            return r.fail("shell.convex_radius", "is larger than the smallest half extent of a shell box");
        Shell s;
        s.material = useMaterial(lib, scene, m);
        s.thickness = wall;
        s.convexRadius = static_cast<float>(shellRadius);
        scene.shell = s;
    }
    {
        const int m = indexOfId(lib.materials, foreignMaterial);
        if (m < 0)
            return r.fail("physics.foreign_material", "names no material: '" + foreignMaterial + "'");
        scene.foreignMaterial = useMaterial(lib, scene, m);
    }

    const Value* place = r.get("place", true);
    if (place && place->type != Value::Type::Array)
        return r.fail("place", "must be an array");
    if (place && place->items.size() > kMaxPlacements)
        return r.fail("place", "holds more than 4096 entries");
    bool haveSource = false;
    for (std::size_t i = 0; place && i < place->items.size(); ++i)
    {
        const std::string at = "place[" + std::to_string(i) + "]";
        Reader p(place->items[i], where + "." + at, error);
        std::string propId;
        p.text("prop", propId);
        double pos[3] = {0.0, 0.0, 0.0};
        p.vec3("at", -kMaxLength, kMaxLength, false, pos);
        Placement placement;
        placement.axis = {0.0f, 1.0f, 0.0f};
        if (const Value* rot = p.get("rotation", false))
        {
            Reader q(*rot, where + "." + at + ".rotation", error);
            double axis[3] = {0.0, 0.0, 0.0};
            if (q.vec3("axis", -1000.0, 1000.0, false, axis))
            {
                const double len = std::sqrt(axis[0] * axis[0] + axis[1] * axis[1] + axis[2] * axis[2]);
                if (!(len > 0.0))
                    q.fail("axis", "must not be the zero vector");
                else
                    placement.axis = {static_cast<float>(axis[0] / len), static_cast<float>(axis[1] / len),
                                      static_cast<float>(axis[2] / len)};
            }
            if (q.number("radians", -64.0, 64.0, false, d))
                placement.radians = static_cast<float>(d);
            q.finish();
        }
        if (const Value* v = p.get("contents_g", false))
        {
            double grams = 0.0;
            if (p.numberFrom("contents_g", *v, 0.0, 1.0e6, false, grams))
                placement.contentsG = static_cast<float>(grams);
        }
        p.finish();
        if (!r.ok())
            return false;
        const int pi = indexOfId(lib.props, propId);
        if (pi < 0)
            return r.fail(at + ".prop", "names no prop: '" + propId + "'");
        placement.at = {static_cast<float>(pos[0]), static_cast<float>(pos[1]), static_cast<float>(pos[2])};

        const RawProp& raw = lib.props[static_cast<std::size_t>(pi)];
        std::uint32_t propIndex = 0;
        bool found = false;
        for (std::size_t k = 0; k < scene.props.size(); ++k)
        {
            if (scene.props[k].id == raw.prop.id)
            {
                propIndex = static_cast<std::uint32_t>(k);
                found = true;
            }
        }
        if (!found)
        {
            const int mi = indexOfId(lib.materials, raw.material);
            if (mi < 0)
                return r.fail(at + ".prop", "prop '" + raw.prop.id + "' names no material: '" + raw.material + "'");
            Prop prop = raw.prop;
            prop.material = useMaterial(lib, scene, mi);
            scene.props.push_back(prop);
            propIndex = static_cast<std::uint32_t>(scene.props.size() - 1);
        }
        placement.prop = propIndex;
        const Prop& prop = scene.props[propIndex];
        if (placement.contentsG)
        {
            if (!prop.container)
                return r.fail(at + ".contents_g", "prop '" + prop.id + "' holds no liquid");
            if (*placement.contentsG > prop.container->capacityG)
                return r.fail(at + ".contents_g", "is more than the prop's capacity_g (" +
                                                      std::to_string(prop.container->capacityG) + ")");
        }
        if (prop.heater)
        {
            const Heater& heater = *prop.heater;
            if (heater.warms == Heater::Warms::Air)
            {
                if (haveSource)
                    return r.fail(at, "a second heater that warms the air; the heat system takes one");
                const double cell = static_cast<double>(scene.cellSize);
                const double cx = pos[0] / cell;
                const double cy = pos[1] / cell;
                const double cz = pos[2] / cell;
                if (!(cx >= 0.0 && cx < scene.cellsX && cy >= 0.0 && cy < scene.cellsY && cz >= 0.0 && cz < scene.cellsZ))
                    return r.fail(at + ".at", "a heater that warms the air must sit inside the grid");
                // Watts into degrees per step in the cell that holds the centre: W * 1000 mJ/J / 60 steps/s,
                // over the heat the cell holds per degree.
                const double perDegreeMj = cell * cell * cell * SIM_AIR_HEAT_CAPACITY_MJ_PER_M3_K;
                const double degrees = static_cast<double>(heater.powerW) * 1000.0 / 60.0 / perDegreeMj;
                if (!(degrees <= 100.0))
                    return r.fail(at + ".prop", "heater '" + prop.id + "' adds " + std::to_string(degrees) +
                                                     " degrees per step to a cell this size; the most is 100");
                scene.sourceX = static_cast<std::int32_t>(cx);
                scene.sourceY = static_cast<std::int32_t>(cy);
                scene.sourceZ = static_cast<std::int32_t>(cz);
                scene.sourceAmount = toFixed(degrees);
                scene.airHeater = static_cast<std::int32_t>(scene.heaters.size());
                haveSource = true;
            }
            scene.heaters.push_back(static_cast<std::uint32_t>(scene.placements.size()));
        }
        scene.placements.push_back(placement);
    }
    if (const Value* chains = r.get("chains", false))
    {
        if (chains->type != Value::Type::Array)
            return r.fail("chains", "must be an array");
        if (chains->items.size() > kMaxChains)
            return r.fail("chains", "holds more than 16 entries");
        for (std::size_t i = 0; i < chains->items.size(); ++i)
            if (!readChain(chains->items[i], where + ".chains[" + std::to_string(i) + "]", lib, scene, error))
                return false;
    }
    return r.finish();
}

void hashString(Hasher& h, const std::string& s)
{
    h.value(static_cast<std::uint64_t>(s.size()));
    h.bytes(s.data(), s.size());
}

template <typename T>
void hashOptional(Hasher& h, const std::optional<T>& v)
{
    h.value(static_cast<std::uint8_t>(v.has_value() ? 1 : 0));
    if (v)
        h.value(*v);
}
} // namespace

std::uint64_t Scene::hash() const
{
    Hasher h;
    hashString(h, id);
    h.value(cellsX);
    h.value(cellsY);
    h.value(cellsZ);
    h.value(cellSize);
    h.value(ambientHeat);
    h.value(conductivity);
    h.value(divisor);
    for (float g : gravity)
        h.value(g);
    h.value(foreignMaterial);
    // Written only when a scene sets it, so scenes that do not keep their earlier hash.
    if (exchangeDivisor)
    {
        h.value(std::uint8_t{0xA1});
        h.value(*exchangeDivisor);
    }
    h.value(static_cast<std::uint8_t>(shell.has_value() ? 1 : 0));
    if (shell)
    {
        h.value(shell->material);
        h.value(shell->thickness);
        h.value(shell->convexRadius);
    }
    h.value(static_cast<std::uint64_t>(materials.size()));
    for (const Material& m : materials)
    {
        // The source and licence lines are provenance, not simulation input, so they are not hashed.
        hashString(h, m.id);
        h.value(m.density);
        h.value(m.friction);
        h.value(m.restitution);
        hashOptional(h, m.conductivity);
        hashOptional(h, m.specificHeat);
        hashOptional(h, m.ignitionTemperature);
        hashOptional(h, m.waterCapacity);
        hashOptional(h, m.waterReleaseRate);
        hashOptional(h, m.airCoupling);
    }
    h.value(static_cast<std::uint64_t>(props.size()));
    for (const Prop& p : props)
    {
        hashString(h, p.id);
        h.value(p.kind);
        h.value(p.material);
        h.value(p.isStatic);
        h.value(p.continuous);
        h.value(p.half);
        h.value(p.convexRadius);
        h.value(static_cast<std::uint8_t>(p.container.has_value() ? 1 : 0));
        if (p.container)
        {
            h.value(p.container->capacityG);
            h.value(p.container->contentsG);
            h.value(p.container->openingAt);
            h.value(p.container->openingDir);
            h.value(p.container->evaporationMgPerStep);
        }
        // The light block is for the host and is not hashed.
        h.value(static_cast<std::uint8_t>(p.heater.has_value() ? 1 : 0));
        if (p.heater)
        {
            h.value(static_cast<std::uint8_t>(p.heater->warms));
            h.value(p.heater->powerW);
            hashOptional(h, p.heater->maxC);
            h.value(p.heater->switched);
            h.value(p.heater->reachM);
            h.value(p.heater->contactM);
        }
    }
    h.value(static_cast<std::uint64_t>(placements.size()));
    for (const Placement& p : placements)
    {
        h.value(p.prop);
        h.value(p.at);
        h.value(p.axis);
        h.value(p.radians);
        hashOptional(h, p.contentsG);
    }
    // Only a scene with chains hashes them, so a scene without any keeps the hash it had before
    // chains existed.
    if (!chains.empty())
        h.value(static_cast<std::uint64_t>(chains.size()));
    for (const Chain& c : chains)
    {
        h.value(c.anchor);
        h.value(c.links);
        h.value(c.linkLength);
        h.value(c.linkHalfWidth);
        h.value(c.linkMass);
        h.value(c.linkMaterial);
        h.value(c.lamp);
        h.value(c.swingTwist);
        h.value(c.swingLimit);
        h.value(c.damping);
    }
    h.value(sourceX);
    h.value(sourceY);
    h.value(sourceZ);
    h.value(sourceAmount);
    return h.result();
}

SimWorldDesc Scene::worldDesc() const
{
    SimWorldDesc d{};
    d.cells_x = cellsX;
    d.cells_y = cellsY;
    d.cells_z = cellsZ;
    d.cell_size = cellSize;
    d.ambient_heat = ambientHeat;
    d.conductivity = conductivity;
    d.divisor = divisor;
    d.source_x = sourceX;
    d.source_y = sourceY;
    d.source_z = sourceZ;
    d.source_amount = sourceAmount;
    d.gravity[0] = gravity[0];
    d.gravity[1] = gravity[1];
    d.gravity[2] = gravity[2];
    return d;
}

bool load(const std::vector<File>& files, std::string_view sceneId, Scene& out, std::string& error)
{
    error.clear();
    std::vector<Entry> sceneEntries;
    std::vector<Entry> propEntries;
    std::vector<Entry> materialEntries;
    for (std::size_t i = 0; i < files.size(); ++i)
    {
        std::vector<Entry>* into = nullptr;
        switch (files[i].kind)
        {
        case SIM_CONTENT_SCENE: into = &sceneEntries; break;
        case SIM_CONTENT_PROP: into = &propEntries; break;
        case SIM_CONTENT_MATERIAL: into = &materialEntries; break;
        default:
            error = "content file " + std::to_string(i) + ": unknown kind " + std::to_string(files[i].kind);
            return false;
        }
        if (!readFile(files[i], i, *into, error))
            return false;
    }

    Library lib;
    for (const Entry& e : materialEntries)
    {
        Material m;
        if (!readMaterial(e, m, error))
            return false;
        lib.materials.push_back(std::move(m));
    }
    for (const Entry& e : propEntries)
    {
        RawProp p;
        if (!readProp(e, p, error))
            return false;
        lib.props.push_back(std::move(p));
    }

    bool found = false;
    for (const Entry& e : sceneEntries)
    {
        Scene scene;
        if (!resolveScene(e, lib, scene, error))
            return false;
        if (e.id == sceneId)
        {
            out = std::move(scene);
            found = true;
        }
    }
    if (!found)
    {
        error = "no scene with id '" + std::string(sceneId) + "' in the content files";
        return false;
    }
    return true;
}
} // namespace sim::scene
