#include "scene/aspects.hpp"
#include "scene/container_aspect.hpp"
#include "scene/json.hpp"
#include "scene/reader.hpp"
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
constexpr std::size_t kMaxBlinds = 16;
constexpr std::int64_t kMaxBlindSlats = 64;
constexpr std::int32_t kMaxHeatDivisor = 1 << 20;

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

// A prop file as read: its own keys, with the aspect blocks still unread JSON. `extends` is
// resolved when every file is known, so a prop may name one that appears later.
struct RawProp
{
    std::string id;
    std::string extends;                   // another prop's id, or empty
    std::string material;                  // this file's own material id, or empty; resolved: the one the prop has
    const Value* aspects = nullptr;        // the "aspects" object, or null
    Prop prop;                             // filled by resolveProp
    bool resolved = false;
    const std::string& idRef() const { return id; }
};

inline const std::string& idOf(const Material& m) { return m.id; }
inline const std::string& idOf(const RawProp& p) { return p.idRef(); }

bool readProp(const Entry& entry, const AspectRegistry& registry, RawProp& out, std::string& error)
{
    const std::string where = "prop " + entry.id;
    Reader r(entry.value, where, error);
    r.get("id", true);
    r.passThrough();
    out.id = entry.id;
    r.text("extends", out.extends, false);
    r.text("material", out.material, false);
    if (const Value* aspects = r.get("aspects", false))
    {
        if (aspects->type != Value::Type::Object)
            return r.fail("aspects", "must be an object of named blocks");
        out.aspects = aspects;
        for (const std::string& name : aspects->keys)
        {
            if (!registry.find(name))
                return r.fail("aspects." + name, "no system owns an aspect called '" + name + "'");
        }
    }
    return r.finish();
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

// Reads one prop's effective aspects: its own blocks over those of the props it extends, a block
// of the prop replacing the whole block of the same name from a base. The blocks go to their owners
// in registry order, so `body` is read before any block that needs the collision box.
bool resolveProp(Library& lib, std::size_t index, const AspectRegistry& registry, std::string& error)
{
    std::vector<std::size_t> chain{index};
    while (!lib.props[chain.back()].extends.empty())
    {
        const RawProp& at = lib.props[chain.back()];
        const int base = indexOfId(lib.props, at.extends);
        if (base < 0)
        {
            error = "prop " + at.id + ".extends: names no prop: '" + at.extends + "'";
            return false;
        }
        for (std::size_t c = 0; c < chain.size(); ++c)
        {
            if (chain[c] == static_cast<std::size_t>(base))
            {
                std::string path;
                for (std::size_t k = c; k < chain.size(); ++k)
                    path += lib.props[chain[k]].id + " -> ";
                error = "prop " + at.id + ".extends: forms a cycle: " + path + lib.props[chain[c]].id;
                return false;
            }
        }
        chain.push_back(static_cast<std::size_t>(base));
    }

    const std::vector<AspectRegistry::Entry>& entries = registry.entries();
    std::vector<const Value*> blocks(entries.size(), nullptr);
    std::string material;
    for (std::size_t k = chain.size(); k-- > 0;)
    {
        const RawProp& p = lib.props[chain[k]];
        if (!p.material.empty())
            material = p.material;
        if (!p.aspects)
            continue;
        for (std::size_t i = 0; i < p.aspects->keys.size(); ++i)
        {
            const AspectRegistry::Entry* e = registry.find(p.aspects->keys[i]);
            blocks[static_cast<std::size_t>(e - entries.data())] = &p.aspects->values[i];
        }
    }

    RawProp& raw = lib.props[index];
    const std::string where = "prop " + raw.id;
    if (material.empty())
    {
        error = where + ".material: is missing";
        return false;
    }
    raw.material = material;
    Prop& prop = raw.prop;
    prop = Prop{};
    prop.id = raw.id;
    for (std::size_t i = 0; i < entries.size(); ++i)
    {
        const AspectRegistry::Entry& e = entries[i];
        const std::string at = where + ".aspects." + e.info.name;
        if (!blocks[i])
        {
            if (e.info.required)
            {
                error = at + ": is missing";
                return false;
            }
            continue;
        }
        const std::size_t offset = prop.bytes.size();
        AspectRead in{*blocks[i], at, prop, prop.bytes, error};
        if (!e.info.read(in))
        {
            if (error.empty())
                error = at + ": refused";
            return false;
        }
        if (!error.empty())
            return false;
        if (e.info.hostOnly)
        {
            prop.bytes.resize(offset);
            continue;
        }
        AspectBlock block;
        block.id = e.id;
        block.offset = static_cast<std::uint32_t>(offset);
        block.size = static_cast<std::uint32_t>(prop.bytes.size() - offset);
        prop.blocks.push_back(block);
    }
    raw.resolved = true;
    return true;
}

// The scene's index of library prop `libraryIndex`, adding it the first time it is used. False
// with `why` set when its material is unknown.
bool useProp(const Library& lib, Scene& scene, int libraryIndex, std::uint32_t& out, std::string& why)
{
    const RawProp& raw = lib.props[static_cast<std::size_t>(libraryIndex)];
    for (std::size_t k = 0; k < scene.props.size(); ++k)
    {
        if (scene.props[k].id == raw.id)
        {
            out = static_cast<std::uint32_t>(k);
            return true;
        }
    }
    const int mi = indexOfId(lib.materials, raw.material);
    if (mi < 0)
    {
        why = "prop '" + raw.id + "' names no material: '" + raw.material + "'";
        return false;
    }
    Prop prop = raw.prop;
    prop.material = useMaterial(lib, scene, mi);
    scene.props.push_back(std::move(prop));
    out = static_cast<std::uint32_t>(scene.props.size() - 1);
    return true;
}

// `joint` and `swing_limit`, shared by chains and blinds: ball joints, or swing-twist joints with a
// limit above 0. `joint` was already read into `joint`.
void readJoint(Reader& c, const std::string& joint, bool& swingTwist, float& swingLimit)
{
    double d = 0.0;
    if (c.ok() && joint != "point" && joint != "swing_twist")
        c.fail("joint", "must be point or swing_twist");
    swingTwist = joint == "swing_twist";
    if (c.number("swing_limit", 0.0, 1.5, false, d, swingTwist))
        swingLimit = static_cast<float>(d);
    if (c.ok() && swingTwist && !(swingLimit > 0.0f))
        c.fail("swing_limit", "must be above 0 for a swing_twist joint");
    if (c.ok() && !swingTwist && c.get("swing_limit", false))
        c.fail("swing_limit", "applies to swing_twist joints only");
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
    readJoint(c, joint, chain.swingTwist, chain.swingLimit);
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
    std::string why;
    if (!useProp(lib, scene, pi, propIndex, why))
        return c.fail("lamp", why);
    chain.lamp = propIndex;
    // The lamp hangs with its top at the last joint; it must clear the floor.
    const double lampBottom = anchor[1] - static_cast<double>(chain.links) * static_cast<double>(chain.linkLength) -
                              2.0 * static_cast<double>(scene.props[propIndex].half.y);
    if (!(lampBottom > 0.0))
        return c.fail("links", "chain and lamp hang below the floor");
    scene.chains.push_back(chain);
    return true;
}

// One "blinds" entry: slats hung on two cords from a rail.
bool readBlind(const Value& value, const std::string& where, const Library& lib, Scene& scene, std::string& error)
{
    Reader c(value, where, error);
    Blind blind;
    double d = 0.0;
    std::int64_t n = 0;
    double top[3] = {0.0, 0.0, 0.0};
    if (c.vec3("top", 0.0, kMaxLength, false, top))
    {
        const double extent[3] = {scene.cellsX * static_cast<double>(scene.cellSize),
                                  scene.cellsY * static_cast<double>(scene.cellSize),
                                  scene.cellsZ * static_cast<double>(scene.cellSize)};
        for (int i = 0; i < 3; ++i)
            if (top[i] > extent[i])
                c.fail("top", "lies outside the room's grid");
        blind.top = {static_cast<float>(top[0]), static_cast<float>(top[1]), static_cast<float>(top[2])};
    }
    std::string along;
    if (c.text("along", along) && along != "x" && along != "z")
        c.fail("along", "must be x or z");
    blind.alongZ = along == "z";
    if (c.integer("slats", 1, kMaxBlindSlats, n))
        blind.slats = static_cast<std::uint32_t>(n);
    if (c.number("pitch", 0.0, 1.0, true, d))
        blind.pitch = static_cast<float>(d);
    if (c.number("tilt", -1.5, 1.5, false, d))
        blind.tilt = static_cast<float>(d);
    if (c.number("cord_inset", 0.0, 10.0, false, d))
        blind.cordInset = static_cast<float>(d);
    if (c.number("link_half_width", 0.0, 1.0, true, d))
    {
        if (c.ok() && d > blind.pitch * 0.5)
            c.fail("link_half_width", "is more than half of pitch");
        blind.linkHalfWidth = static_cast<float>(d);
    }
    if (c.number("link_mass", 0.0, 100.0, true, d))
        blind.linkMass = static_cast<float>(d);
    std::string materialId;
    std::string slatId;
    std::string joint;
    c.text("link_material", materialId);
    c.text("slat", slatId);
    c.text("joint", joint);
    readJoint(c, joint, blind.swingTwist, blind.swingLimit);
    if (c.number("damping", 0.0, 10.0, false, d))
        blind.damping = static_cast<float>(d);
    c.finish();
    if (!c.ok())
        return false;

    const int mi = indexOfId(lib.materials, materialId);
    if (mi < 0)
        return c.fail("link_material", "names no material: '" + materialId + "'");
    blind.linkMaterial = useMaterial(lib, scene, mi);
    const int pi = indexOfId(lib.props, slatId);
    if (pi < 0)
        return c.fail("slat", "names no prop: '" + slatId + "'");
    if (lib.props[static_cast<std::size_t>(pi)].prop.isStatic)
        return c.fail("slat", "names a static prop; a hanging slat must move");
    std::uint32_t propIndex = 0;
    std::string why;
    if (!useProp(lib, scene, pi, propIndex, why))
        return c.fail("slat", why);
    blind.slat = propIndex;
    const Prop& slat = scene.props[propIndex];
    // Each cord meets its slat on the slat's long axis, inside its length.
    if (!(static_cast<double>(blind.cordInset) < static_cast<double>(slat.half.x)))
        return c.fail("cord_inset", "reaches past the middle of the slat");
    // A slat must clear the one below it at any tilt, or they could start in contact. Its half
    // height at any tilt is at most its half thickness plus its half width.
    const double reach = static_cast<double>(slat.half.y) + static_cast<double>(slat.half.z);
    if (!(2.0 * reach < static_cast<double>(blind.pitch)))
        return c.fail("pitch", "is less than the height of a slat turned on edge");
    const double bottom = top[1] - static_cast<double>(blind.slats) * static_cast<double>(blind.pitch) - reach;
    if (!(bottom > 0.0))
        return c.fail("slats", "the blind hangs below the floor");
    scene.blinds.push_back(blind);
    return true;
}

bool resolveScene(const Entry& entry, const Library& lib, const AspectRegistry& aspects, Scene& scene, std::string& error)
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

        std::uint32_t propIndex = 0;
        std::string why;
        if (!useProp(lib, scene, pi, propIndex, why))
            return r.fail(at + ".prop", why);
        placement.prop = propIndex;
        // Each aspect the prop carries sees the placement: a system that derives something from where
        // it stands does so here, and the placement joins that aspect's list of users.
        const Prop& prop = scene.props[propIndex];
        const std::string placeWhere = where + "." + at;
        if (placement.contentsG)
        {
            std::size_t size = 0;
            ContainerAspect container{};
            const std::uint8_t* data = prop.aspect(aspectId("container"), &size);
            if (!aspectCopy(data, size, container))
                return r.fail(at + ".contents_g", "prop '" + prop.id + "' holds no liquid");
            if (*placement.contentsG > container.capacityG)
                return r.fail(at + ".contents_g", "is more than the prop's capacity_g (" +
                                                      std::to_string(container.capacityG) + ")");
        }
        for (const AspectRegistry::Entry& e : aspects.entries())
        {
            std::size_t size = 0;
            const std::uint8_t* data = prop.aspect(e.id, &size);
            if (!prop.has(e.id))
                continue;
            Scene::AspectUsers* users = nullptr;
            for (Scene::AspectUsers& u : scene.users)
                if (u.id == e.id)
                    users = &u;
            if (!users)
            {
                scene.users.push_back(Scene::AspectUsers{e.id, {}});
                users = &scene.users.back();
            }
            if (e.info.place)
            {
                AspectPlace hook{scene,
                                  prop,
                                  data,
                                  size,
                                  static_cast<std::uint32_t>(users->placements.size()),
                                  static_cast<std::uint32_t>(scene.placements.size()),
                                  pos,
                                  placeWhere,
                                  error};
                if (!e.info.place(hook))
                {
                    if (error.empty())
                        error = placeWhere + ": refused";
                    return false;
                }
            }
            users->placements.push_back(static_cast<std::uint32_t>(scene.placements.size()));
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
    if (const Value* blinds = r.get("blinds", false))
    {
        if (blinds->type != Value::Type::Array)
            return r.fail("blinds", "must be an array");
        if (blinds->items.size() > kMaxBlinds)
            return r.fail("blinds", "holds more than 16 entries");
        for (std::size_t i = 0; i < blinds->items.size(); ++i)
            if (!readBlind(blinds->items[i], where + ".blinds[" + std::to_string(i) + "]", lib, scene, error))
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
        // Each aspect block the prop carries, by id and as its owner's bytes. A host-only aspect
        // (light) is not stored, so it is not hashed.
        h.value(static_cast<std::uint64_t>(p.blocks.size()));
        for (const AspectBlock& b : p.blocks)
        {
            h.value(b.id);
            h.value(b.size);
            h.bytes(p.bytes.data() + b.offset, b.size);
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
    // As chains: only a scene with blinds hashes them.
    if (!blinds.empty())
    {
        h.value(std::uint8_t{0xB1});
        h.value(static_cast<std::uint64_t>(blinds.size()));
    }
    for (const Blind& b : blinds)
    {
        h.value(b.top);
        h.value(b.alongZ);
        h.value(b.slat);
        h.value(b.slats);
        h.value(b.pitch);
        h.value(b.tilt);
        h.value(b.cordInset);
        h.value(b.linkHalfWidth);
        h.value(b.linkMass);
        h.value(b.linkMaterial);
        h.value(b.swingTwist);
        h.value(b.swingLimit);
        h.value(b.damping);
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
    return load(files, sceneId, out, error, defaultAspects());
}

bool load(const std::vector<File>& files, std::string_view sceneId, Scene& out, std::string& error,
          const AspectRegistry& aspects)
{
    error.clear();
    if (!aspects.error().empty())
    {
        error = "aspects: " + aspects.error();
        return false;
    }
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
        if (!readProp(e, aspects, p, error))
            return false;
        lib.props.push_back(std::move(p));
    }
    for (std::size_t i = 0; i < lib.props.size(); ++i)
        if (!resolveProp(lib, i, aspects, error))
            return false;

    bool found = false;
    for (const Entry& e : sceneEntries)
    {
        Scene scene;
        if (!resolveScene(e, lib, aspects, scene, error))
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
