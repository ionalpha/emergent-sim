#include "scene/bundle.hpp"

#include "core/hash.hpp"
#include "scene/aspects.hpp"
#include "scene/container_aspect.hpp"
#include "sim/heat.h"

#include <cmath>
#include <initializer_list>
#include <string>
#include <vector>
#include <utility>

namespace sim
{
Scene::Scene()
    : latent(SIM_DEFAULT_LATENT_MJ_PER_MG),
      absorbPermille(SIM_DEFAULT_ABSORB_PERMILLE),
      exchangeDivisor(SIM_DEFAULT_EXCHANGE_DIVISOR),
      airCapacity(SIM_DEFAULT_AIR_J_M3_K),
      saturationAt20(SIM_DEFAULT_SATURATION_MG_M3_AT_20C),
      reachMm(SIM_DEFAULT_WIPE_REACH_MM),
      boilC(SIM_DEFAULT_BOIL_C),
      waterHeat(SIM_DEFAULT_WATER_HEAT_J_KG_K),
      wallCoupling(SIM_DEFAULT_VESSEL_WALL_W_M2_K)
{
    desc.gravity[1] = -9.81f; // m/s^2, Y up; a bundle has no gravity field
}

namespace
{
constexpr int kMaxDepth = 8;
constexpr std::size_t kMaxNodes = 8192;
constexpr std::size_t kMaxString = 64;
constexpr int kSceneVersion = 1;

// ---- A small JSON reader: bounded depth, node count and string length, no allocation surprises.
// Numbers are built from integer digits and one exact power-of-ten scaling (IEEE division of two
// exactly representable values), so they do not depend on the C library or the locale.

struct Json
{
    enum class Type { Null, Bool, Number, String, Array, Object } type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    bool isInt = false;
    std::int64_t integer = 0;
    std::string string;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;

    const Json* find(const char* key) const
    {
        for (const auto& m : members)
            if (m.first == key)
                return &m.second;
        return nullptr;
    }
};

class Parser
{
public:
    Parser(const char* p, std::size_t n) : m_p(p), m_n(n) {}

    bool parse(Json& out, std::string& error)
    {
        skip();
        if (!value(out, 0))
        {
            error = "json: " + m_error + " at byte " + std::to_string(m_i);
            return false;
        }
        skip();
        if (m_i != m_n)
        {
            error = "json: trailing bytes at byte " + std::to_string(m_i);
            return false;
        }
        return true;
    }

private:
    bool fail(const char* why)
    {
        if (m_error.empty())
            m_error = why;
        return false;
    }

    void skip()
    {
        while (m_i < m_n && (m_p[m_i] == ' ' || m_p[m_i] == '\n' || m_p[m_i] == '\r' || m_p[m_i] == '\t'))
            ++m_i;
    }

    bool literal(const char* word)
    {
        std::size_t k = 0;
        while (word[k])
        {
            if (m_i + k >= m_n || m_p[m_i + k] != word[k])
                return false;
            ++k;
        }
        m_i += k;
        return true;
    }

    bool str(std::string& out)
    {
        ++m_i; // opening quote
        while (m_i < m_n && m_p[m_i] != '"')
        {
            const unsigned char c = static_cast<unsigned char>(m_p[m_i]);
            if (c < 0x20)
                return fail("control character in string");
            if (c == '\\')
            {
                if (m_i + 1 >= m_n)
                    return fail("bad escape");
                const char e = m_p[m_i + 1];
                if (e != '"' && e != '\\' && e != '/')
                    return fail("only \\\", \\\\ and \\/ escapes are accepted");
                out.push_back(e);
                m_i += 2;
            }
            else
            {
                out.push_back(static_cast<char>(c));
                ++m_i;
            }
            if (out.size() > kMaxString)
                return fail("string longer than 64 bytes");
        }
        if (m_i >= m_n)
            return fail("unterminated string");
        ++m_i;
        return true;
    }

    bool number(Json& out)
    {
        bool negative = false;
        if (m_p[m_i] == '-')
        {
            negative = true;
            ++m_i;
        }
        std::int64_t mantissa = 0;
        int digits = 0;
        int fraction = 0;
        bool any = false;
        bool real = false;
        while (m_i < m_n && m_p[m_i] >= '0' && m_p[m_i] <= '9')
        {
            any = true;
            if (++digits > 15)
                return fail("number has more than 15 digits");
            mantissa = mantissa * 10 + (m_p[m_i++] - '0');
        }
        if (!any)
            return fail("bad number");
        if (m_i < m_n && m_p[m_i] == '.')
        {
            real = true;
            ++m_i;
            bool frac = false;
            while (m_i < m_n && m_p[m_i] >= '0' && m_p[m_i] <= '9')
            {
                frac = true;
                if (++digits > 15)
                    return fail("number has more than 15 digits");
                mantissa = mantissa * 10 + (m_p[m_i++] - '0');
                ++fraction;
            }
            if (!frac)
                return fail("bad number");
        }
        int exponent = 0;
        if (m_i < m_n && (m_p[m_i] == 'e' || m_p[m_i] == 'E'))
        {
            real = true;
            ++m_i;
            bool expNegative = false;
            if (m_i < m_n && (m_p[m_i] == '+' || m_p[m_i] == '-'))
                expNegative = m_p[m_i++] == '-';
            bool anyExp = false;
            while (m_i < m_n && m_p[m_i] >= '0' && m_p[m_i] <= '9')
            {
                anyExp = true;
                exponent = exponent * 10 + (m_p[m_i++] - '0');
                if (exponent > 100)
                    return fail("exponent out of range");
            }
            if (!anyExp)
                return fail("bad number");
            if (expNegative)
                exponent = -exponent;
        }
        const int scale = exponent - fraction;
        if (scale > 22 || scale < -22)
            return fail("number out of range");
        double v = static_cast<double>(mantissa);
        double p = 1.0;
        for (int k = 0; k < (scale < 0 ? -scale : scale); ++k)
            p *= 10.0;
        v = scale < 0 ? v / p : v * p;
        out.type = Json::Type::Number;
        out.number = negative ? -v : v;
        out.isInt = !real;
        out.integer = negative ? -mantissa : mantissa;
        return true;
    }

    bool value(Json& out, int depth)
    {
        if (depth > kMaxDepth)
            return fail("nesting deeper than 8");
        if (++m_nodes > kMaxNodes)
            return fail("more than 8192 values");
        if (m_i >= m_n)
            return fail("unexpected end");
        const char c = m_p[m_i];
        if (c == '{')
        {
            out.type = Json::Type::Object;
            ++m_i;
            skip();
            if (m_i < m_n && m_p[m_i] == '}')
            {
                ++m_i;
                return true;
            }
            for (;;)
            {
                skip();
                if (m_i >= m_n || m_p[m_i] != '"')
                    return fail("expected a key");
                std::string key;
                if (!str(key))
                    return false;
                for (const auto& m : out.members)
                    if (m.first == key)
                        return fail("duplicate key");
                skip();
                if (m_i >= m_n || m_p[m_i] != ':')
                    return fail("expected ':'");
                ++m_i;
                skip();
                Json v;
                if (!value(v, depth + 1))
                    return false;
                out.members.emplace_back(std::move(key), std::move(v));
                skip();
                if (m_i < m_n && m_p[m_i] == ',')
                {
                    ++m_i;
                    continue;
                }
                if (m_i < m_n && m_p[m_i] == '}')
                {
                    ++m_i;
                    return true;
                }
                return fail("expected ',' or '}'");
            }
        }
        if (c == '[')
        {
            out.type = Json::Type::Array;
            ++m_i;
            skip();
            if (m_i < m_n && m_p[m_i] == ']')
            {
                ++m_i;
                return true;
            }
            for (;;)
            {
                skip();
                Json v;
                if (!value(v, depth + 1))
                    return false;
                out.items.push_back(std::move(v));
                skip();
                if (m_i < m_n && m_p[m_i] == ',')
                {
                    ++m_i;
                    continue;
                }
                if (m_i < m_n && m_p[m_i] == ']')
                {
                    ++m_i;
                    return true;
                }
                return fail("expected ',' or ']'");
            }
        }
        if (c == '"')
        {
            out.type = Json::Type::String;
            return str(out.string);
        }
        if (c == 't')
        {
            out.type = Json::Type::Bool;
            out.boolean = true;
            return literal("true") || fail("bad literal");
        }
        if (c == 'f')
        {
            out.type = Json::Type::Bool;
            return literal("false") || fail("bad literal");
        }
        if (c == 'n')
            return literal("null") || fail("bad literal");
        if (c == '-' || (c >= '0' && c <= '9'))
            return number(out);
        return fail("unexpected character");
    }

    const char* m_p;
    std::size_t m_n;
    std::size_t m_i = 0;
    std::size_t m_nodes = 0;
    std::string m_error;
};

// ---- Reading fields with paths in the error --------------------------------------------------

struct Fail
{
    std::string* error;
    bool operator()(const std::string& path, const std::string& why) const
    {
        if (error->empty())
            *error = path + ": " + why;
        return false;
    }
};

bool validId(const std::string& s)
{
    if (s.empty() || s.size() > 31)
        return false;
    for (char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'))
            return false;
    return true;
}

bool onlyKeys(const Json& obj, const std::string& path, std::initializer_list<const char*> allowed, const Fail& fail)
{
    if (obj.type != Json::Type::Object)
        return fail(path, "expected an object");
    for (const auto& m : obj.members)
    {
        bool ok = false;
        for (const char* a : allowed)
            ok = ok || m.first == a;
        if (!ok)
            return fail(path + "." + m.first, "unknown field");
    }
    return true;
}

// Reads an optional integer field in [lo, hi]. A missing field leaves `out` as it was.
bool readInt(const Json& obj, const char* key, const std::string& path, std::int64_t lo, std::int64_t hi,
             std::int64_t& out, const Fail& fail)
{
    const Json* v = obj.find(key);
    if (!v)
        return true;
    const std::string p = path + "." + key;
    if (v->type != Json::Type::Number || !v->isInt)
        return fail(p, "expected an integer");
    if (v->integer < lo || v->integer > hi)
        return fail(p, "must be in " + std::to_string(lo) + ".." + std::to_string(hi));
    out = v->integer;
    return true;
}

bool readInt32(const Json& obj, const char* key, const std::string& path, std::int64_t lo, std::int64_t hi,
               std::int32_t& out, const Fail& fail)
{
    std::int64_t v = out;
    if (!readInt(obj, key, path, lo, hi, v, fail))
        return false;
    out = static_cast<std::int32_t>(v);
    return true;
}

bool readReal(const Json& obj, const char* key, const std::string& path, double lo, double hi, double& out,
              const Fail& fail)
{
    const Json* v = obj.find(key);
    if (!v)
        return true;
    const std::string p = path + "." + key;
    if (v->type != Json::Type::Number)
        return fail(p, "expected a number");
    if (!(v->number >= lo && v->number <= hi))
        return fail(p, "out of range");
    out = v->number;
    return true;
}

bool readBool(const Json& obj, const char* key, const std::string& path, bool& out, const Fail& fail)
{
    const Json* v = obj.find(key);
    if (!v)
        return true;
    if (v->type != Json::Type::Bool)
        return fail(path + "." + key, "expected true or false");
    out = v->boolean;
    return true;
}

bool readString(const Json& obj, const char* key, const std::string& path, std::string& out, bool required,
                const Fail& fail)
{
    const Json* v = obj.find(key);
    if (!v)
        return required ? fail(path + "." + key, "missing") : true;
    if (v->type != Json::Type::String)
        return fail(path + "." + key, "expected a string");
    out = v->string;
    return true;
}

bool readVec3(const Json& obj, const char* key, const std::string& path, double lo, double hi, Vec3& out,
              bool required, const Fail& fail)
{
    const Json* v = obj.find(key);
    if (!v)
        return required ? fail(path + "." + key, "missing") : true;
    const std::string p = path + "." + key;
    if (v->type != Json::Type::Array || v->items.size() != 3)
        return fail(p, "expected three numbers");
    float f[3];
    for (int i = 0; i < 3; ++i)
    {
        const Json& n = v->items[static_cast<std::size_t>(i)];
        if (n.type != Json::Type::Number || !(n.number >= lo && n.number <= hi))
            return fail(p + "[" + std::to_string(i) + "]", "expected a number in range");
        f[i] = static_cast<float>(n.number);
    }
    out = {f[0], f[1], f[2]};
    return true;
}

std::int32_t fixedFromC(double c)
{
    return static_cast<std::int32_t>(c * static_cast<double>(SIM_FIXED_ONE) + (c >= 0.0 ? 0.5 : -0.5));
}

// A bundle prop is a wall or floor of the room ("room") or anything else ("prop"). What a prop
// does (heats, holds water, wicks) comes from its material and the aspects a scene gives it, never
// from its kind.
bool kindFromName(const std::string& s, SimObjectKind& out)
{
    if (s == "room")
        out = SIM_OBJECT_ROOM;
    else if (s == "prop")
        out = SIM_OBJECT_PROP;
    else
        return false;
    return true;
}

bool readMaterial(const Json& j, const std::string& path, MaterialDesc& m, const Fail& fail)
{
    if (!onlyKeys(j, path, {"id", "density_kg_m3", "specific_heat_j_kg_k", "capacity_mg", "rate_mg_per_step", "film",
                            "wipes", "surface_c", "air_coupling_w_m2_k"}, fail))
        return false;
    if (!readString(j, "id", path, m.id, true, fail))
        return false;
    if (!validId(m.id))
        return fail(path + ".id", "lowercase letters, digits and underscores, 1 to 31 characters");
    std::int64_t cap = 0;
    if (!readInt32(j, "density_kg_m3", path, 1, 30000, m.densityKgM3, fail) ||
        !readInt32(j, "specific_heat_j_kg_k", path, 1, 10000, m.specificHeatJKgK, fail) ||
        !readInt(j, "capacity_mg", path, 0, kMaxCapacityMg, cap, fail) ||
        !readInt32(j, "rate_mg_per_step", path, 0, 10000000, m.rateMgPerStep, fail) ||
        !readInt32(j, "air_coupling_w_m2_k", path, 0, 1000, m.airCouplingWM2K, fail) ||
        !readBool(j, "film", path, m.film, fail) || !readBool(j, "wipes", path, m.wipes, fail))
        return false;
    m.capacityMg = cap;
    if (j.find("surface_c"))
    {
        m.hasSurfaceC = true;
        if (!readInt32(j, "surface_c", path, kMinHeatC, kMaxHeatC, m.surfaceC, fail))
            return false;
    }
    return true;
}

bool readProp(const Json& j, const std::string& path, PropDesc& p, const Fail& fail)
{
    if (!onlyKeys(j, path, {"id", "kind", "material", "shape", "half", "at", "axis", "angle_rad", "static", "water_mg", "initial_c"},
                  fail))
        return false;
    std::string kind = "prop";
    std::string shape = "box";
    double angle = 0.0;
    std::int64_t water = 0;
    if (!readString(j, "id", path, p.id, true, fail) || !readString(j, "material", path, p.material, true, fail) ||
        !readString(j, "kind", path, kind, false, fail) || !readString(j, "shape", path, shape, false, fail))
        return false;
    if (!validId(p.id))
        return fail(path + ".id", "lowercase letters, digits and underscores, 1 to 31 characters");
    if (!kindFromName(kind, p.kind))
        return fail(path + ".kind", "must be \"room\" or \"prop\", not \"" + kind + "\"");
    if (shape == "box")
        p.shape = SIM_SHAPE_BOX;
    else if (shape == "capsule")
        p.shape = SIM_SHAPE_CAPSULE;
    else
        return fail(path + ".shape", "unknown shape \"" + shape + "\"");
    if (!readVec3(j, "half", path, 0.001, 1000.0, p.extents, true, fail) ||
        !readVec3(j, "at", path, -10000.0, 10000.0, p.position, true, fail) ||
        !readVec3(j, "axis", path, -1.0, 1.0, p.axis, false, fail) ||
        !readReal(j, "angle_rad", path, -7.0, 7.0, angle, fail) || !readBool(j, "static", path, p.isStatic, fail) ||
        !readInt(j, "water_mg", path, 0, kMaxCapacityMg, water, fail))
        return false;
    if (j.find("initial_c") && !readInt32(j, "initial_c", path, kMinHeatC, kMaxHeatC, p.initialC, fail))
        return false;
    p.angle = static_cast<float>(angle);
    p.waterMg = water;
    return true;
}

void hashString(Hasher& h, const std::string& s)
{
    h.value(static_cast<std::uint64_t>(s.size()));
    h.bytes(s.data(), s.size());
}
} // namespace

std::uint64_t sceneDigest(const Scene& s)
{
    Hasher h;
    h.value(kSceneVersion);
    h.value(s.desc.cells_x);
    h.value(s.desc.cells_y);
    h.value(s.desc.cells_z);
    h.value(s.desc.cell_size);
    h.value(s.desc.ambient_heat);
    h.value(s.desc.conductivity);
    h.value(s.desc.divisor);
    h.value(s.desc.source_x);
    h.value(s.desc.source_y);
    h.value(s.desc.source_z);
    h.value(s.desc.source_amount);
    for (float g : s.desc.gravity)
        h.value(g);
    h.value(s.maxBodies);
    h.value(s.humidityPermille);
    h.value(s.open);
    h.value(s.exportPermille);
    h.value(s.latent);
    h.value(s.absorbPermille);
    h.value(s.exchangeDivisor);
    h.value(s.airCapacity);
    h.value(s.saturationAt20);
    h.value(s.reachMm);
    h.value(s.boilC);
    h.value(s.waterHeat);
    h.value(s.wallCoupling);
    h.value(static_cast<std::uint64_t>(s.materials.size()));
    for (const MaterialDesc& m : s.materials)
    {
        hashString(h, m.id);
        h.value(m.densityKgM3);
        h.value(m.specificHeatJKgK);
        h.value(m.capacityMg);
        h.value(m.rateMgPerStep);
        h.value(m.film);
        h.value(m.wipes);
        h.value(m.hasSurfaceC);
        h.value(m.surfaceC);
        h.value(m.airCouplingWM2K);
    }
    h.value(static_cast<std::uint64_t>(s.props.size()));
    for (const PropDesc& p : s.props)
    {
        hashString(h, p.id);
        h.value(p.kind);
        hashString(h, p.material);
        h.value(p.shape);
        h.value(p.extents);
        h.value(p.isStatic);
        h.value(p.position);
        h.value(p.axis);
        h.value(p.angle);
        h.value(p.waterMg);
        h.value(p.initialC);
        h.value(p.vesselCapacityMg);
        h.value(p.vesselEvaporationMgPerStep);
        if (p.vesselCapacityMg)
            h.value(p.exposedAreaCm2);
    }
    return h.result();
}

bool validateScene(Scene& s, std::string& error)
{
    const Fail fail{&error};
    const SimWorldDesc& d = s.desc;
    for (std::int32_t n : {d.cells_x, d.cells_y, d.cells_z})
        if (n < 1 || n > 512)
            return fail("grid.cells", "each axis must be 1..512");
    if (static_cast<std::int64_t>(d.cells_x) * d.cells_y * d.cells_z > kMaxSceneCells)
        return fail("grid.cells", "more than 16777216 cells in total");
    if (!(std::isfinite(d.cell_size) && d.cell_size > 0.0f && d.cell_size <= 100.0f))
        return fail("grid.cell_size_m", "must be in (0, 100]");
    const double edge = d.cell_size;
    if (edge * edge * edge * 1206000.0 > SIM_HEAT_MAX_CELL_CAPACITY_MJ)
        return fail("grid.cell_size_m", "cell heat capacity exceeds the supported range");
    if (d.ambient_heat < kMinHeatC * SIM_FIXED_ONE || d.ambient_heat > kMaxHeatC * SIM_FIXED_ONE)
        return fail("heat.ambient_c", "must be in -100..1000");
    if (d.conductivity < 0 || d.conductivity > 16 || d.divisor <= 6 * d.conductivity)
        return fail("heat.conductivity", "0..16 and divisor must exceed 6 * conductivity");
    const bool noSource = d.source_x == -1 && d.source_y == -1 && d.source_z == -1;
    if (!noSource && (d.source_x < 0 || d.source_y < 0 || d.source_z < 0 || d.source_x >= d.cells_x ||
                      d.source_y >= d.cells_y || d.source_z >= d.cells_z))
        return fail("heat.source.cell", "outside the grid");
    if (d.source_amount > kMaxSourceC * SIM_FIXED_ONE || d.source_amount < -kMaxSourceC * SIM_FIXED_ONE)
        return fail("heat.source.amount_c", "magnitude must be at most 100");
    if (s.maxBodies < 1 || s.maxBodies > kMaxSceneBodies)
        return fail("limits.max_bodies", "must be 1..4096");
    if (s.humidityPermille < 0 || s.humidityPermille > 1000 || s.exportPermille < 0 || s.exportPermille > 1000)
        return fail("air", "permille values must be 0..1000");
    if (s.materials.size() > kMaxSceneMaterials)
        return fail("materials", "more than 64 materials");
    if (s.props.size() > kMaxSceneProps)
        return fail("props", "more than 512 props");

    for (std::size_t i = 0; i < s.materials.size(); ++i)
        for (std::size_t k = 0; k < i; ++k)
            if (s.materials[i].id == s.materials[k].id)
                return fail("materials[" + std::to_string(i) + "].id", "duplicate id \"" + s.materials[i].id + "\"");
    for (std::size_t i = 0; i < s.props.size(); ++i)
    {
        PropDesc& p = s.props[i];
        const std::string path = "props[" + std::to_string(i) + "]";
        for (std::size_t k = 0; k < i; ++k)
            if (s.props[k].id == p.id)
                return fail(path + ".id", "duplicate id \"" + p.id + "\"");
        p.materialIndex = -1;
        for (std::size_t m = 0; m < s.materials.size(); ++m)
            if (s.materials[m].id == p.material)
                p.materialIndex = static_cast<std::int32_t>(m);
        if (p.materialIndex < 0)
            return fail(path + ".material", "unknown material \"" + p.material + "\"");
        const MaterialDesc& m = s.materials[static_cast<std::size_t>(p.materialIndex)];
        if (p.waterMg > m.capacityMg)
            return fail(path + ".water_mg", "more than the material's capacity_mg");
        if (!isFinite(p.extents) || !isFinite(p.position) || !isFinite(p.axis))
            return fail(path, "non-finite value");
        if (p.angle != 0.0f && dot(p.axis, p.axis) < 0.25f)
            return fail(path + ".axis", "needs a non-zero axis when angle_rad is not 0");
    }
    s.digest = sceneDigest(s);
    return true;
}

bool parseScene(const char* bytes, std::size_t size, Scene& out, std::string& error)
{
    error.clear();
    const Fail fail{&error};
    if (!bytes || size == 0)
        return fail("scene", "no bytes");
    if (size > kMaxSceneBytes)
        return fail("scene", "more than 65536 bytes");
    Json root;
    {
        Parser parser(bytes, size);
        if (!parser.parse(root, error))
            return false;
    }
    if (!onlyKeys(root, "scene", {"id", "name", "version", "grid", "heat", "air", "limits", "materials", "props"}, fail))
        return false;
    std::string id;
    if (!readString(root, "id", "scene", id, true, fail))
        return false;
    std::int64_t version = kSceneVersion;
    if (!readInt(root, "version", "scene", 1, 1000, version, fail))
        return false;
    if (version != kSceneVersion)
        return fail("scene.version", "unsupported version " + std::to_string(version));

    Scene s;
    // The defaults a bundle may leave out: the 4 x 2.5 x 3 m room grid and its heat kernel.
    s.desc.cells_x = 16;
    s.desc.cells_y = 10;
    s.desc.cells_z = 12;
    s.desc.cell_size = 0.25f;
    s.desc.conductivity = 1;
    s.desc.divisor = 8;
    s.desc.source_x = s.desc.source_y = s.desc.source_z = -1;
    s.desc.source_amount = 0;
    s.desc.ambient_heat = 16 * SIM_FIXED_ONE;

    const Json* grid = root.find("grid");
    if (!grid)
        return fail("scene.grid", "missing");
    if (!onlyKeys(*grid, "grid", {"cells", "cell_size_m"}, fail))
        return false;
    if (const Json* cells = grid->find("cells"))
    {
        if (cells->type != Json::Type::Array || cells->items.size() != 3)
            return fail("grid.cells", "expected three integers");
        std::int32_t* targets[3] = {&s.desc.cells_x, &s.desc.cells_y, &s.desc.cells_z};
        for (std::size_t i = 0; i < 3; ++i)
        {
            const Json& n = cells->items[i];
            if (n.type != Json::Type::Number || !n.isInt || n.integer < 1 || n.integer > 512)
                return fail("grid.cells[" + std::to_string(i) + "]", "expected an integer in 1..512");
            *targets[i] = static_cast<std::int32_t>(n.integer);
        }
    }
    else
        return fail("grid.cells", "missing");
    double cellSize = 0.0;
    if (!readReal(*grid, "cell_size_m", "grid", 0.001, 100.0, cellSize, fail))
        return false;
    if (!grid->find("cell_size_m"))
        return fail("grid.cell_size_m", "missing");
    s.desc.cell_size = static_cast<float>(cellSize);

    if (const Json* heat = root.find("heat"))
    {
        if (!onlyKeys(*heat, "heat", {"ambient_c", "conductivity", "divisor", "source"}, fail))
            return false;
        double ambient = 16.0;
        if (!readReal(*heat, "ambient_c", "heat", kMinHeatC, kMaxHeatC, ambient, fail) ||
            !readInt32(*heat, "conductivity", "heat", 0, 16, s.desc.conductivity, fail) ||
            !readInt32(*heat, "divisor", "heat", 1, 1000000, s.desc.divisor, fail))
            return false;
        s.desc.ambient_heat = fixedFromC(ambient);
        if (const Json* src = heat->find("source"))
        {
            if (!onlyKeys(*src, "heat.source", {"cell", "amount_c"}, fail))
                return false;
            const Json* cell = src->find("cell");
            if (!cell || cell->type != Json::Type::Array || cell->items.size() != 3)
                return fail("heat.source.cell", "expected three integers");
            std::int32_t* t[3] = {&s.desc.source_x, &s.desc.source_y, &s.desc.source_z};
            for (std::size_t i = 0; i < 3; ++i)
            {
                const Json& n = cell->items[i];
                if (n.type != Json::Type::Number || !n.isInt || n.integer < 0 || n.integer > 511)
                    return fail("heat.source.cell[" + std::to_string(i) + "]", "expected an integer in 0..511");
                *t[i] = static_cast<std::int32_t>(n.integer);
            }
            double amount = 0.0;
            if (!readReal(*src, "amount_c", "heat.source", -kMaxSourceC, kMaxSourceC, amount, fail))
                return false;
            s.desc.source_amount = fixedFromC(amount);
        }
    }
    else
    {
        s.desc.conductivity = 1;
        s.desc.divisor = 8;
    }

    if (const Json* air = root.find("air"))
    {
        if (!onlyKeys(*air, "air", {"humidity_permille", "open", "export_permille",
                                    "latent_mj_per_mg",
                                    "absorb_permille",
                                    "exchange_divisor",
                                    "air_j_m3_k",
                                    "saturation_mg_m3_at_20c",
                                    "wipe_reach_mm",
                                    "boil_c",
                                    "water_heat_j_kg_k",
                                    "vessel_wall_w_m2_k"}, fail) ||
            !readInt32(*air, "vessel_wall_w_m2_k", "air", 1, 100000, s.wallCoupling, fail) ||
            !readInt32(*air, "boil_c", "air", 1, 100, s.boilC, fail) ||
            !readInt32(*air, "water_heat_j_kg_k", "air", 1000, 10000, s.waterHeat, fail) ||
            !readInt32(*air, "latent_mj_per_mg", "air", 1, 5000, s.latent, fail) ||
            !readInt32(*air, "absorb_permille", "air", 0, 1000, s.absorbPermille, fail) ||
            !readInt32(*air, "exchange_divisor", "air", 2, 1000, s.exchangeDivisor, fail) ||
            !readInt32(*air, "air_j_m3_k", "air", 100, 5000, s.airCapacity, fail) ||
            !readInt32(*air, "saturation_mg_m3_at_20c", "air", 1, 100000, s.saturationAt20, fail) ||
            !readInt32(*air, "wipe_reach_mm", "air", 1, 10000, s.reachMm, fail) ||
            !readInt32(*air, "humidity_permille", "air", 0, 1000, s.humidityPermille, fail) ||
            !readBool(*air, "open", "air", s.open, fail) ||
            !readInt32(*air, "export_permille", "air", 0, 1000, s.exportPermille, fail))
            return false;
    }
    if (const Json* limits = root.find("limits"))
    {
        if (!onlyKeys(*limits, "limits", {"max_bodies"}, fail) ||
            !readInt32(*limits, "max_bodies", "limits", 1, kMaxSceneBodies, s.maxBodies, fail))
            return false;
    }

    const Json* materials = root.find("materials");
    if (!materials || materials->type != Json::Type::Array)
        return fail("scene.materials", "expected an array");
    if (materials->items.size() > kMaxSceneMaterials)
        return fail("scene.materials", "more than 64 materials");
    for (std::size_t i = 0; i < materials->items.size(); ++i)
    {
        MaterialDesc m;
        if (!readMaterial(materials->items[i], "materials[" + std::to_string(i) + "]", m, fail))
            return false;
        s.materials.push_back(std::move(m));
    }
    const Json* props = root.find("props");
    if (!props || props->type != Json::Type::Array)
        return fail("scene.props", "expected an array");
    if (props->items.size() > kMaxSceneProps)
        return fail("scene.props", "more than 512 props");
    for (std::size_t i = 0; i < props->items.size(); ++i)
    {
        PropDesc p;
        if (!readProp(props->items[i], "props[" + std::to_string(i) + "]", p, fail))
            return false;
        s.props.push_back(std::move(p));
    }
    if (!validateScene(s, error))
        return false;
    out = std::move(s);
    return true;
}

Scene sceneFromContent(const SimWorldDesc& desc, const scene::Scene* content)
{
    Scene s;
    s.desc = desc;
    s.desc.scene = nullptr;
    s.maxBodies = 1024;
    if (content)
    {
        if (content->exchangeDivisor)
            s.exchangeDivisor = *content->exchangeDivisor;
        for (const scene::Material& m : content->materials)
        {
            MaterialDesc d;
            d.id = m.id;
            d.densityKgM3 = static_cast<std::int32_t>(std::lround(m.density));
            // A material that gives no specific heat keeps the MaterialDesc default.
            if (m.specificHeat)
                d.specificHeatJKgK = static_cast<std::int32_t>(std::lround(*m.specificHeat));
            if (m.airCoupling)
                d.airCouplingWM2K = static_cast<std::int32_t>(std::lround(*m.airCoupling));
            s.materials.push_back(std::move(d));
        }
        // Several placements of one prop need distinct ids; the first keeps the prop's own id.
        std::vector<std::int32_t> uses(content->props.size(), 0);
        for (const scene::Placement& placement : content->placements)
        {
            const scene::Prop& prop = content->props[placement.prop];
            PropDesc p;
            const std::int32_t n = uses[placement.prop]++;
            p.id = n == 0 ? prop.id : prop.id + "_" + std::to_string(n);
            p.kind = prop.kind;
            p.material = content->materials[prop.material].id;
            p.materialIndex = static_cast<std::int32_t>(prop.material);
            p.shape = prop.shape;
            p.extents = prop.half;
            p.position = placement.at;
            p.isStatic = prop.isStatic;
            p.axis = placement.axis;
            p.angle = placement.radians;
            std::size_t blockSize = 0;
            scene::ContainerAspect container{};
            const std::uint8_t* block = prop.aspect(scene::aspectId("container"), &blockSize);
            if (scene::aspectCopy(block, blockSize, container))
            {
                const float grams = placement.contentsG ? *placement.contentsG : container.contentsG;
                p.waterMg = std::llround(static_cast<double>(grams) * 1000.0);
                p.vesselCapacityMg = std::llround(static_cast<double>(container.capacityG) * 1000.0);
                p.vesselEvaporationMgPerStep = container.evaporationMgPerStep;
                p.exposedAreaCm2 = container.exposedAreaCm2;
            }
            s.props.push_back(std::move(p));
        }
    }
    s.digest = sceneDigest(s);
    return s;
}

scene::Scene contentFromBundle(const Scene& bundle)
{
    scene::Scene c;
    c.id = "bundle";
    c.cellsX = bundle.desc.cells_x;
    c.cellsY = bundle.desc.cells_y;
    c.cellsZ = bundle.desc.cells_z;
    c.cellSize = bundle.desc.cell_size;
    c.ambientHeat = bundle.desc.ambient_heat;
    c.conductivity = bundle.desc.conductivity;
    c.divisor = bundle.desc.divisor;
    for (int i = 0; i < 3; ++i)
        c.gravity[i] = bundle.desc.gravity[i];
    for (const MaterialDesc& m : bundle.materials)
    {
        scene::Material d;
        d.id = m.id;
        d.density = static_cast<float>(m.densityKgM3);
        d.friction = kBundleFriction;
        d.restitution = 0.0f;
        d.specificHeat = static_cast<float>(m.specificHeatJKgK);
        d.source = "bundle";
        c.materials.push_back(std::move(d));
    }
    if (c.materials.empty())
    {
        scene::Material d;
        d.id = "default";
        d.density = 1000.0f;
        d.friction = kBundleFriction;
        c.materials.push_back(std::move(d));
    }
    c.foreignMaterial = 0;
    for (const PropDesc& p : bundle.props)
    {
        scene::Prop prop;
        prop.id = p.id;
        prop.kind = p.kind;
        prop.material = static_cast<std::uint32_t>(p.materialIndex < 0 ? 0 : p.materialIndex);
        prop.isStatic = p.isStatic;
        prop.half = p.extents;
        prop.convexRadius = kBundleConvexRadius;
        scene::Placement placement;
        placement.prop = static_cast<std::uint32_t>(c.props.size());
        placement.at = p.position;
        placement.axis = p.axis;
        placement.radians = p.angle;
        c.props.push_back(std::move(prop));
        c.placements.push_back(placement);
    }
    return c;
}
} // namespace sim
