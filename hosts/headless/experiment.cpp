#include "experiment.hpp"

#include "replay.hpp"
#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/rigid_bodies.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <set>

namespace headless
{
using json::Value;

const char* verdictName(Verdict v)
{
    switch (v)
    {
    case Verdict::Pass: return "pass";
    case Verdict::Fail: return "fail";
    case Verdict::Invalid: return "invalid";
    case Verdict::Unsupported: return "unsupported";
    case Verdict::Error: return "error";
    }
    return "?";
}

namespace
{
enum class Class
{
    Determinism,
    Measured,
    Observed
};

enum class Kind
{
    ReplayMatches,
    RestoreMatches,
    Measure,
    HeatTotal,
    ObjectCount,
    Character,
    ObjectPose
};

enum class Op
{
    Eq,
    Ne,
    Lt,
    Le,
    Gt,
    Ge,
    Within
};

const char* className(Class c)
{
    switch (c)
    {
    case Class::Determinism: return "determinism";
    case Class::Measured: return "measured";
    case Class::Observed: return "observed";
    }
    return "?";
}

struct Assertion
{
    std::string id;
    Class cls = Class::Observed;
    Kind kind = Kind::HeatTotal;
    int64_t at = 0;
    // comparison
    Op op = Op::Eq;
    bool valueIsInt = false;
    int64_t valueInt = 0;
    double value = 0.0;
    double tolerance = 0.0;
    // targets
    std::string key;   // measure
    uint32_t seat = 0; // character
    std::string field; // character, object_pose
    int64_t index = 0; // object_pose
    int64_t restoreSteps = 0;
};

struct Spec
{
    std::string id;
    std::string claim;
    int64_t steps = 0;
    int64_t maxTotalSteps = kMaxTotalStepsCeiling;
    std::string sceneDigest; // optional
    std::vector<std::string> systems;
    struct SeatSpec
    {
        std::string name;
        float spawn[3];
        bool hasSpawn = false;
    };
    std::vector<SeatSpec> seats;
    std::vector<Event> events;
    std::vector<Assertion> assertions;
};

struct Errors
{
    std::vector<std::string> list;
    void add(const std::string& path, const std::string& what) { list.push_back(path + ": " + what); }
    bool any() const { return !list.empty(); }
};

bool nameOk(const std::string& s, bool allowDigits = true)
{
    if (s.empty() || s.size() > 128)
        return false;
    for (const char c : s)
    {
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '.' || c == '-' ||
                        (allowDigits && c >= '0' && c <= '9');
        if (!ok)
            return false;
    }
    return true;
}

// A measure key: a name, optionally followed by `:` and a prop id (`holder:pan`, `boiling:pan`).
bool measureKeyOk(const std::string& s)
{
    if (s.empty() || s.size() > 128)
        return false;
    for (const char c : s)
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.' ||
              c == '-' || c == ':'))
            return false;
    return true;
}

// Rejects any key not in `allowed`.
void onlyKeys(const Value& obj, std::initializer_list<const char*> allowed, const std::string& path, Errors& err)
{
    for (const auto& m : obj.members)
    {
        bool known = false;
        for (const char* a : allowed)
            if (m.first == a)
                known = true;
        if (!known)
            err.add(path, "unknown field '" + m.first + "'");
    }
}

bool intIn(const Value* v, int64_t lo, int64_t hi, int64_t& out)
{
    if (!v || v->type != Value::Type::Int || v->i < lo || v->i > hi)
        return false;
    out = v->i;
    return true;
}

bool numberArray(const Value* v, size_t n, float* out)
{
    if (!v || v->type != Value::Type::Array || v->items.size() != n)
        return false;
    for (size_t i = 0; i < n; ++i)
    {
        if (!v->items[i].isNumber() || !std::isfinite(v->items[i].asDouble()))
            return false;
        out[i] = static_cast<float>(v->items[i].asDouble());
    }
    return true;
}

bool parseOp(const std::string& s, Op& op)
{
    static const std::pair<const char*, Op> table[] = {{"eq", Op::Eq}, {"ne", Op::Ne}, {"lt", Op::Lt},
                                                       {"le", Op::Le}, {"gt", Op::Gt}, {"ge", Op::Ge},
                                                       {"within", Op::Within}};
    for (const auto& t : table)
        if (s == t.first)
        {
            op = t.second;
            return true;
        }
    return false;
}

bool parseEvidence(const std::string& s, Class& c)
{
    if (s == "determinism")
        c = Class::Determinism;
    else if (s == "measured")
        c = Class::Measured;
    else if (s == "observed")
        c = Class::Observed;
    else
        return false;
    return true;
}

bool parseKind(const std::string& s, Kind& k)
{
    static const std::pair<const char*, Kind> table[] = {
        {"replay_matches", Kind::ReplayMatches}, {"restore_matches", Kind::RestoreMatches},
        {"measure", Kind::Measure},              {"heat_total", Kind::HeatTotal},
        {"object_count", Kind::ObjectCount},     {"character", Kind::Character},
        {"object_pose", Kind::ObjectPose}};
    for (const auto& t : table)
        if (s == t.first)
        {
            k = t.second;
            return true;
        }
    return false;
}

Class classOf(Kind k)
{
    switch (k)
    {
    case Kind::ReplayMatches:
    case Kind::RestoreMatches: return Class::Determinism;
    case Kind::Measure: return Class::Measured;
    default: return Class::Observed;
    }
}

bool characterField(const std::string& f)
{
    static const char* names[] = {"feet_x", "feet_y", "feet_z", "vel_x", "vel_y", "vel_z", "yaw", "grounded"};
    for (const char* n : names)
        if (f == n)
            return true;
    return false;
}

bool poseField(const std::string& f)
{
    static const char* names[] = {"x", "y", "z", "qx", "qy", "qz", "qw"};
    for (const char* n : names)
        if (f == n)
            return true;
    return false;
}

void parseAssertion(const Value& a, size_t index, const Spec& spec, Assertion& out, Errors& err)
{
    const std::string path = "assertions[" + std::to_string(index) + "]";
    if (a.type != Value::Type::Object)
    {
        err.add(path, "must be an object");
        return;
    }
    onlyKeys(a, {"id", "evidence", "kind", "at", "op", "value", "tolerance", "key", "seat", "field", "index", "steps"},
             path, err);
    const Value* id = a.find("id");
    if (!id || id->type != Value::Type::String || !nameOk(id->s))
        err.add(path + ".id", "required, letters digits . _ - only, at most 128 characters");
    else
        out.id = id->s;
    const Value* ev = a.find("evidence");
    Class declared = Class::Observed;
    if (!ev || ev->type != Value::Type::String || !parseEvidence(ev->s, declared))
        err.add(path + ".evidence", "must be one of determinism, measured, observed");
    const Value* kind = a.find("kind");
    if (!kind || kind->type != Value::Type::String || !parseKind(kind->s, out.kind))
    {
        err.add(path + ".kind", "must be one of replay_matches, restore_matches, measure, heat_total, "
                                "object_count, character, object_pose");
        return;
    }
    out.cls = classOf(out.kind);
    if (ev && ev->type == Value::Type::String && declared != out.cls)
        err.add(path + ".evidence", std::string("kind '") + kind->s + "' is " + className(out.cls) + " evidence, not " +
                                        ev->s);

    out.at = spec.steps;
    if (a.find("at") && !intIn(a.find("at"), 0, spec.steps, out.at))
        err.add(path + ".at", "must be an integer from 0 to steps");

    const bool determinismKind = out.cls == Class::Determinism;
    if (determinismKind)
    {
        for (const char* k : {"op", "value", "tolerance", "key", "seat", "field", "index"})
            if (a.find(k))
                err.add(path + "." + k, "does not apply to a determinism assertion");
        if (out.kind == Kind::ReplayMatches)
        {
            if (a.find("at") || a.find("steps"))
                err.add(path, "replay_matches takes no 'at' or 'steps'");
        }
        else
        {
            int64_t steps = 0;
            if (!a.find("at") || !intIn(a.find("steps"), 1, spec.steps, steps))
                err.add(path, "restore_matches needs 'at' and 'steps' (at least 1)");
            else if (out.at + steps > spec.steps)
                err.add(path, "at + steps is beyond the experiment's steps");
            out.restoreSteps = steps;
        }
        return;
    }
    if (a.find("steps"))
        err.add(path + ".steps", "only restore_matches takes 'steps'");

    const Value* op = a.find("op");
    if (!op || op->type != Value::Type::String || !parseOp(op->s, out.op))
        err.add(path + ".op", "must be one of eq, ne, lt, le, gt, ge, within");
    const Value* value = a.find("value");
    if (!value || !value->isNumber() || !std::isfinite(value->asDouble()))
        err.add(path + ".value", "must be a finite number");
    else
    {
        out.value = value->asDouble();
        out.valueIsInt = value->type == Value::Type::Int;
        out.valueInt = value->i;
    }
    const Value* tol = a.find("tolerance");
    if (out.op == Op::Within)
    {
        if (!tol || !tol->isNumber() || !(tol->asDouble() >= 0.0) || !std::isfinite(tol->asDouble()))
            err.add(path + ".tolerance", "within needs a tolerance of 0 or more");
        else
            out.tolerance = tol->asDouble();
    }
    else if (tol)
        err.add(path + ".tolerance", "only the within operator takes a tolerance");

    if (out.kind == Kind::Measure)
    {
        const Value* key = a.find("key");
        if (!key || key->type != Value::Type::String || !measureKeyOk(key->s))
            err.add(path + ".key", "required, letters, digits, _ and : only");
        else
            out.key = key->s;
        if (value && value->type != Value::Type::Int)
            err.add(path + ".value", "a measured value is an integer");
        if (tol && tol->type != Value::Type::Int)
            err.add(path + ".tolerance", "a measured tolerance is an integer");
        for (const char* k : {"seat", "field", "index"})
            if (a.find(k))
                err.add(path + "." + k, "does not apply to measure");
    }
    else if (out.kind == Kind::Character)
    {
        const Value* seat = a.find("seat");
        out.seat = 0;
        if (!seat || seat->type != Value::Type::String)
            err.add(path + ".seat", "required seat name");
        else
        {
            for (size_t i = 0; i < spec.seats.size(); ++i)
                if (spec.seats[i].name == seat->s)
                    out.seat = static_cast<uint32_t>(i + 1);
            if (out.seat == 0)
                err.add(path + ".seat", "unknown seat '" + seat->s + "'");
        }
        const Value* field = a.find("field");
        if (!field || field->type != Value::Type::String || !characterField(field->s))
            err.add(path + ".field", "must be one of feet_x feet_y feet_z vel_x vel_y vel_z yaw grounded");
        else
            out.field = field->s;
        for (const char* k : {"key", "index"})
            if (a.find(k))
                err.add(path + "." + k, "does not apply to character");
    }
    else if (out.kind == Kind::ObjectPose)
    {
        if (!intIn(a.find("index"), 0, 1'000'000, out.index))
            err.add(path + ".index", "required object index, 0 or more");
        const Value* field = a.find("field");
        if (!field || field->type != Value::Type::String || !poseField(field->s))
            err.add(path + ".field", "must be one of x y z qx qy qz qw");
        else
            out.field = field->s;
        for (const char* k : {"key", "seat"})
            if (a.find(k))
                err.add(path + "." + k, "does not apply to object_pose");
    }
    else
    {
        for (const char* k : {"key", "seat", "field", "index"})
            if (a.find(k))
                err.add(path + "." + k, "does not apply to this kind");
    }
}

bool parseSpec(const Value& root, Spec& spec, Errors& err)
{
    if (root.type != Value::Type::Object)
    {
        err.add("$", "an experiment is a JSON object");
        return false;
    }
    onlyKeys(root, {"format", "id", "title", "description", "mechanism", "provenance", "claim", "exercises", "steps",
                    "limits", "systems", "scene_digest", "seats", "events", "assertions"},
             "$", err);
    for (const char* k : {"title", "description"})
        if (const Value* t = root.find(k))
            if (t->type != Value::Type::String || t->s.empty() || t->s.size() > 2000)
                err.add(k, "must be a string of 1 to 2000 characters");
    if (const Value* m = root.find("mechanism"))
        if (m->type != Value::Type::String || !nameOk(m->s, true))
            err.add("mechanism", "must name the rule or gap the experiment exercises");
    if (const Value* p = root.find("provenance"))
    {
        if (p->type != Value::Type::Object)
            err.add("provenance", "must be an object with author, source and license");
        else
        {
            onlyKeys(*p, {"author", "source", "license"}, "provenance", err);
            for (const char* k : {"author", "source", "license"})
            {
                const Value* f = p->find(k);
                if (!f || f->type != Value::Type::String || f->s.empty() || f->s.size() > 200)
                    err.add(std::string("provenance.") + k, "required string of at most 200 characters");
            }
        }
    }
    const Value* format = root.find("format");
    if (!format || format->type != Value::Type::String || format->s != "sim-experiment/1")
        err.add("format", "must be \"sim-experiment/1\"");
    const Value* id = root.find("id");
    if (!id || id->type != Value::Type::String || !nameOk(id->s))
        err.add("id", "required, letters digits . _ - only, at most 128 characters");
    else
        spec.id = id->s;
    const Value* claim = root.find("claim");
    if (!claim || claim->type != Value::Type::String || claim->s.empty() || claim->s.size() > 1000)
        err.add("claim", "required, one sentence of at most 1000 characters saying what the experiment shows");
    else
        spec.claim = claim->s;
    if (const Value* ex = root.find("exercises"))
    {
        bool ok = ex->type == Value::Type::Array && ex->items.size() <= 16;
        if (ok)
            for (const Value& e : ex->items)
                if (e.type != Value::Type::String || !nameOk(e.s))
                    ok = false;
        if (!ok)
            err.add("exercises", "at most 16 names of the rules the experiment exercises");
    }

    int64_t maxSteps = kMaxStepsCeiling;
    if (const Value* limits = root.find("limits"))
    {
        if (limits->type != Value::Type::Object)
            err.add("limits", "must be an object");
        else
        {
            onlyKeys(*limits, {"max_steps", "max_total_steps"}, "limits", err);
            if (limits->find("max_steps") && !intIn(limits->find("max_steps"), 0, kMaxStepsCeiling, maxSteps))
                err.add("limits.max_steps", "must be an integer from 0 to " + std::to_string(kMaxStepsCeiling));
            if (limits->find("max_total_steps") &&
                !intIn(limits->find("max_total_steps"), 0, kMaxTotalStepsCeiling, spec.maxTotalSteps))
                err.add("limits.max_total_steps",
                        "must be an integer from 0 to " + std::to_string(kMaxTotalStepsCeiling));
        }
    }
    if (!intIn(root.find("steps"), 0, maxSteps, spec.steps))
        err.add("steps", "required integer from 0 to the step limit (" + std::to_string(maxSteps) + ")");

    if (const Value* sys = root.find("systems"))
    {
        bool ok = sys->type == Value::Type::Array && !sys->items.empty() && sys->items.size() <= 16;
        std::vector<std::string> names;
        if (ok)
            for (const Value& s : sys->items)
            {
                if (s.type != Value::Type::String || !nameOk(s.s, false))
                    ok = false;
                else
                    names.push_back(s.s);
            }
        if (!ok)
            err.add("systems", "1 to 16 system names (lower case letters and _)");
        else
            spec.systems = names;
    }
    if (const Value* dig = root.find("scene_digest"))
    {
        if (dig->type != Value::Type::String)
            err.add("scene_digest", "must be a string");
        else
            spec.sceneDigest = dig->s;
    }

    if (const Value* seats = root.find("seats"))
    {
        if (seats->type != Value::Type::Array || seats->items.size() > kMaxSeats - 1)
            err.add("seats", "an array of at most " + std::to_string(kMaxSeats - 1) + " seats");
        else
            for (size_t i = 0; i < seats->items.size(); ++i)
            {
                const Value& s = seats->items[i];
                const std::string path = "seats[" + std::to_string(i) + "]";
                if (s.type != Value::Type::Object)
                {
                    err.add(path, "must be an object");
                    continue;
                }
                onlyKeys(s, {"name", "spawn"}, path, err);
                Spec::SeatSpec ss{};
                const Value* name = s.find("name");
                if (!name || name->type != Value::Type::String || !nameOk(name->s) || name->s == "world")
                    err.add(path + ".name", "required, letters digits . _ - only, and not 'world'");
                else
                {
                    for (const auto& other : spec.seats)
                        if (other.name == name->s)
                            err.add(path + ".name", "duplicate seat name");
                    ss.name = name->s;
                }
                if (s.find("spawn"))
                {
                    if (!numberArray(s.find("spawn"), 3, ss.spawn))
                        err.add(path + ".spawn", "must be [x, y, z] of finite numbers (metres, feet position)");
                    else
                        ss.hasSpawn = true;
                }
                spec.seats.push_back(ss);
            }
    }

    if (const Value* events = root.find("events"))
    {
        if (events->type != Value::Type::Array || events->items.size() > kMaxExperimentEvents)
            err.add("events", "an array of at most " + std::to_string(kMaxExperimentEvents) + " events");
        else
            for (size_t i = 0; i < events->items.size(); ++i)
            {
                const Value& e = events->items[i];
                const std::string path = "events[" + std::to_string(i) + "]";
                if (e.type != Value::Type::Object)
                {
                    err.add(path, "must be an object");
                    continue;
                }
                onlyKeys(e, {"tick", "seat", "type", "seq", "move", "yaw", "flags", "strength", "position", "on"}, path, err);
                if (e.find("position") && !(e.find("type") && e.find("type")->type == Value::Type::String &&
                                            e.find("type")->s == "spawn"))
                    err.add(path + ".position", "only a spawn takes a position");
                Event ev;
                int64_t tick = 0;
                if (!intIn(e.find("tick"), 0, spec.steps > 0 ? spec.steps - 1 : 0, tick) || spec.steps == 0)
                    err.add(path + ".tick", "required integer from 0 to steps - 1");
                ev.tick = static_cast<uint64_t>(tick);
                const Value* seat = e.find("seat");
                if (!seat || seat->type != Value::Type::String)
                    err.add(path + ".seat", "required seat name, or \"world\"");
                else if (seat->s == "world")
                    ev.seat = 0;
                else
                {
                    ev.seat = 0;
                    for (size_t k = 0; k < spec.seats.size(); ++k)
                        if (spec.seats[k].name == seat->s)
                            ev.seat = static_cast<uint32_t>(k + 1);
                    if (ev.seat == 0)
                        err.add(path + ".seat", "unknown seat '" + seat->s + "'");
                }
                int64_t seq = static_cast<int64_t>(i) + 1; // spawns use 0
                if (e.find("seq") && !intIn(e.find("seq"), 1, 0x7FFFFFFFll, seq))
                    err.add(path + ".seq", "must be an integer of 1 or more");
                ev.seq = static_cast<uint32_t>(seq);
                const Value* type = e.find("type");
                if (!type || type->type != Value::Type::String)
                {
                    err.add(path + ".type", "must be spawn, move, shake, wipe or hob");
                    continue;
                }
                if (type->s == "spawn")
                {
                    ev.kind = EventKind::Spawn;
                    ev.seq = 0;
                    if (!numberArray(e.find("position"), 3, ev.v))
                        err.add(path + ".position", "required [x, y, z] of finite numbers (metres, feet position)");
                    for (const char* k : {"move", "yaw", "flags", "strength", "seq"})
                        if (e.find(k))
                            err.add(path + "." + k, "does not apply to a spawn");
                    if (ev.seat == 0 && seat && seat->type == Value::Type::String)
                        err.add(path + ".seat", "the world has no body to spawn");
                }
                else if (type->s == "move")
                {
                    ev.kind = EventKind::Move;
                    float mv[2];
                    if (!numberArray(e.find("move"), 2, mv))
                        err.add(path + ".move", "required [x, z] of finite numbers");
                    else
                    {
                        ev.v[0] = mv[0];
                        ev.v[1] = mv[1];
                    }
                    if (const Value* yaw = e.find("yaw"))
                    {
                        if (!yaw->isNumber() || !std::isfinite(yaw->asDouble()))
                            err.add(path + ".yaw", "must be a finite number (radians)");
                        else
                            ev.yaw = static_cast<float>(yaw->asDouble());
                    }
                    if (const Value* fl = e.find("flags"))
                    {
                        if (fl->type != Value::Type::Array)
                            err.add(path + ".flags", "an array of \"jump\" and \"sprint\"");
                        else
                            for (const Value& f : fl->items)
                            {
                                if (f.type == Value::Type::String && f.s == "jump")
                                    ev.flags |= SIM_MOVE_JUMP;
                                else if (f.type == Value::Type::String && f.s == "sprint")
                                    ev.flags |= SIM_MOVE_SPRINT;
                                else
                                    err.add(path + ".flags", "only \"jump\" and \"sprint\" are known");
                            }
                    }
                    if (e.find("strength"))
                        err.add(path + ".strength", "does not apply to a move");
                    if (e.find("on"))
                        err.add(path + ".on", "does not apply to a move");
                    if (ev.seat == 0 && seat && seat->type == Value::Type::String)
                        err.add(path + ".seat", "the world has no body to move");
                }
                else if (type->s == "shake")
                {
                    ev.kind = EventKind::Shake;
                    const Value* st = e.find("strength");
                    if (!st || !st->isNumber() || !std::isfinite(st->asDouble()) || st->asDouble() < 0.0 ||
                        st->asDouble() > static_cast<double>(SIM_SHAKE_MAX_STRENGTH))
                        err.add(path + ".strength", "required number from 0 to " + std::to_string(SIM_SHAKE_MAX_STRENGTH));
                    else
                        ev.v[0] = static_cast<float>(st->asDouble());
                    for (const char* k : {"move", "yaw", "flags", "on"})
                        if (e.find(k))
                            err.add(path + "." + k, "does not apply to a shake");
                }
                else if (type->s == "wipe")
                {
                    ev.kind = EventKind::Wipe;
                    for (const char* k : {"move", "yaw", "flags", "strength", "on"})
                        if (e.find(k))
                            err.add(path + "." + k, "does not apply to a wipe");
                    if (ev.seat == 0 && seat && seat->type == Value::Type::String)
                        err.add(path + ".seat", "the world has no body to wipe with");
                }
                else if (type->s == "hob")
                {
                    ev.kind = EventKind::Hob;
                    int64_t on = 0;
                    if (!intIn(e.find("on"), 0, 1, on))
                        err.add(path + ".on", "required: 1 to switch the hob on, 0 to switch it off");
                    ev.v[0] = static_cast<float>(on);
                    for (const char* k : {"move", "yaw", "flags", "strength"})
                        if (e.find(k))
                            err.add(path + "." + k, "does not apply to a hob");
                    if (ev.seat == 0 && seat && seat->type == Value::Type::String)
                        err.add(path + ".seat", "the world has no hand to reach a hob with");
                }
                else
                {
                    err.add(path + ".type", "must be spawn, move, shake, wipe or hob");
                    continue;
                }
                spec.events.push_back(ev);
            }
    }

    const Value* assertions = root.find("assertions");
    if (!assertions || assertions->type != Value::Type::Array || assertions->items.empty() ||
        assertions->items.size() > kMaxAssertions)
        err.add("assertions", "required array of 1 to " + std::to_string(kMaxAssertions) + " assertions");
    else
    {
        std::set<std::string> ids;
        for (size_t i = 0; i < assertions->items.size(); ++i)
        {
            Assertion a;
            parseAssertion(assertions->items[i], i, spec, a, err);
            if (!a.id.empty() && !ids.insert(a.id).second)
                err.add("assertions[" + std::to_string(i) + "].id", "duplicate id '" + a.id + "'");
            spec.assertions.push_back(a);
        }
    }

    // Cost: the main run, plus every world the determinism assertions build and step.
    if (!err.any())
    {
        int64_t total = spec.steps;
        for (const Assertion& a : spec.assertions)
        {
            if (a.kind == Kind::ReplayMatches)
                total += spec.steps;
            else if (a.kind == Kind::RestoreMatches)
                total += a.at + a.restoreSteps;
        }
        if (total > spec.maxTotalSteps)
            err.add("limits", "the experiment would step " + std::to_string(total) + " times in total (main run, replays and restores); the limit is " +
                                  std::to_string(spec.maxTotalSteps));
    }
    return !err.any();
}

bool compareInt(int64_t got, const Assertion& a)
{
    switch (a.op)
    {
    case Op::Eq: return got == a.valueInt;
    case Op::Ne: return got != a.valueInt;
    case Op::Lt: return got < a.valueInt;
    case Op::Le: return got <= a.valueInt;
    case Op::Gt: return got > a.valueInt;
    case Op::Ge: return got >= a.valueInt;
    case Op::Within:
    {
        const double diff = std::fabs(static_cast<double>(got) - static_cast<double>(a.valueInt));
        return diff <= a.tolerance;
    }
    }
    return false;
}

bool compareDouble(double got, const Assertion& a)
{
    switch (a.op)
    {
    case Op::Eq: return got == a.value;
    case Op::Ne: return got != a.value;
    case Op::Lt: return got < a.value;
    case Op::Le: return got <= a.value;
    case Op::Gt: return got > a.value;
    case Op::Ge: return got >= a.value;
    case Op::Within: return std::fabs(got - a.value) <= a.tolerance;
    }
    return false;
}

const char* opName(Op op)
{
    switch (op)
    {
    case Op::Eq: return "eq";
    case Op::Ne: return "ne";
    case Op::Lt: return "lt";
    case Op::Le: return "le";
    case Op::Gt: return "gt";
    case Op::Ge: return "ge";
    case Op::Within: return "within";
    }
    return "?";
}

struct Evaluated
{
    std::string status; // pass, fail, unsupported
    Value observed;     // Null if none
    std::string detail;
};

Value numberValue(double d)
{
    return Value::makeNumber(d);
}

Evaluated evaluateRead(const Assertion& a, Session& s)
{
    Evaluated r;
    const SimWorld* w = s.world();
    auto judgeInt = [&](int64_t got) {
        r.observed = Value::makeInt(got);
        r.status = compareInt(got, a) ? "pass" : "fail";
    };
    auto judgeDouble = [&](double got) {
        r.observed = numberValue(got);
        r.status = compareDouble(got, a) ? "pass" : "fail";
    };
    switch (a.kind)
    {
    case Kind::Measure:
    {
        const int64_t got = sim_world_measure(w, a.key.c_str());
        if (got == std::numeric_limits<int64_t>::min())
        {
            r.status = "unsupported";
            r.detail = "the world does not know the measure '" + a.key + "'";
        }
        else
            judgeInt(got);
        break;
    }
    case Kind::HeatTotal: judgeInt(sim_world_heat_total(w)); break;
    case Kind::ObjectCount: judgeInt(sim_world_object_count(w)); break;
    case Kind::Character:
    {
        SimCharacterState st{};
        const SimObjectId actor = s.seatActor(a.seat);
        if (actor == SIM_NO_OBJECT || !sim_world_character_state(w, actor, &st))
        {
            r.status = "unsupported";
            r.detail = "the seat has no character at this tick";
            break;
        }
        const std::string& f = a.field;
        double v = 0;
        if (f == "feet_x") v = st.feet[0];
        else if (f == "feet_y") v = st.feet[1];
        else if (f == "feet_z") v = st.feet[2];
        else if (f == "vel_x") v = st.velocity[0];
        else if (f == "vel_y") v = st.velocity[1];
        else if (f == "vel_z") v = st.velocity[2];
        else if (f == "yaw") v = st.yaw;
        else v = st.grounded;
        judgeDouble(v);
        break;
    }
    case Kind::ObjectPose:
    {
        float pos[3] = {};
        float rot[4] = {};
        if (a.index >= sim_world_object_count(w) ||
            !sim_world_object_pose(w, static_cast<int32_t>(a.index), pos, rot))
        {
            r.status = "unsupported";
            r.detail = "no object with this index";
            break;
        }
        const std::string& f = a.field;
        double v = 0;
        if (f == "x") v = pos[0];
        else if (f == "y") v = pos[1];
        else if (f == "z") v = pos[2];
        else if (f == "qx") v = rot[0];
        else if (f == "qy") v = rot[1];
        else if (f == "qz") v = rot[2];
        else v = rot[3];
        judgeDouble(v);
        break;
    }
    default: break;
    }
    return r;
}

Value hashesJson(const Hashes& h)
{
    Value o = Value::makeObject();
    for (const auto& kv : h.systems)
        o.set(kv.first, Value::makeString(hex64(kv.second)));
    return o;
}

Outcome invalid(const Errors& err)
{
    Outcome o;
    o.verdict = Verdict::Invalid;
    Value r = Value::makeObject();
    r.set("format", Value::makeString("sim-verdict/1"));
    r.set("verdict", Value::makeString("invalid"));
    Value list = Value::makeArray();
    for (const std::string& e : err.list)
        list.push(Value::makeString(e));
    r.set("errors", std::move(list));
    o.report = std::move(r);
    return o;
}
} // namespace

Outcome runExperiment(const std::string& text, const std::string& sceneBytes, bool hasScene)
{
    Errors err;
    Value root;
    std::string jerr;
    if (!json::parse(text, root, jerr))
    {
        err.add("$", "not valid JSON: " + jerr);
        return invalid(err);
    }
    Spec spec;
    if (!parseSpec(root, spec, err))
        return invalid(err);

    Result res;
    auto session = Session::create(sceneBytes, hasScene, spec.systems, res);
    if (!session)
    {
        Outcome o = invalid(err);
        o.verdict = Verdict::Error;
        o.report.members.clear();
        o.report = Value::makeObject();
        o.report.set("format", Value::makeString("sim-verdict/1"));
        o.report.set("experiment", Value::makeString(spec.id));
        o.report.set("verdict", Value::makeString("error"));
        Value list = Value::makeArray();
        list.push(Value::makeString(std::string(statusName(res.status)) + ": " + res.message));
        o.report.set("errors", std::move(list));
        return o;
    }

    const std::string mine = session->sceneDigest();
    if (!spec.sceneDigest.empty() && spec.sceneDigest != mine)
    {
        err.add("scene_digest", "the experiment expects scene " + spec.sceneDigest + " but the scene is " + mine);
        return invalid(err);
    }

    // Seats and events go in before the first step. Any rejection here is a fault in the file.
    for (size_t i = 0; i < spec.seats.size(); ++i)
        session->addSeat();
    // Events are canonical, so delivery order cannot matter. The loader makes that true for files too:
    // every spawn goes in first, whatever position it has in the list, then the rest in file order.
    for (size_t i = 0; i < spec.seats.size(); ++i)
    {
        if (!spec.seats[i].hasSpawn)
            continue;
        Event sp;
        sp.kind = EventKind::Spawn;
        sp.tick = 0;
        sp.seat = static_cast<uint32_t>(i + 1);
        sp.seq = 0;
        sp.v[0] = spec.seats[i].spawn[0];
        sp.v[1] = spec.seats[i].spawn[1];
        sp.v[2] = spec.seats[i].spawn[2];
        const Result r = session->submit(sp);
        if (!r)
            err.add("seats[" + std::to_string(i) + "]", std::string(statusName(r.status)) + ": " + r.message);
    }
    for (int pass = 0; pass < 2; ++pass)
        for (size_t i = 0; i < spec.events.size(); ++i)
        {
            if ((spec.events[i].kind == EventKind::Spawn) != (pass == 0))
                continue;
            const Result r = session->submit(spec.events[i]);
            if (!r)
                err.add("events[" + std::to_string(i) + "]", std::string(statusName(r.status)) + ": " + r.message);
        }
    if (!err.any())
    {
        const Result v = session->validate();
        if (!v)
            err.add("events", std::string(statusName(v.status)) + ": " + v.message);
    }
    if (err.any())
        return invalid(err);

    // Run. Immediate assertions read the live world at their tick; determinism ones wait for the end.
    const bool needRestore = std::any_of(spec.assertions.begin(), spec.assertions.end(),
                                         [](const Assertion& a) { return a.kind == Kind::RestoreMatches; });
    std::map<int64_t, Checkpoint> checkpoints;
    for (const Assertion& a : spec.assertions)
        if (a.kind == Kind::RestoreMatches)
            checkpoints.emplace(a.at, Checkpoint());
    std::vector<Hashes> perTick;
    std::vector<Evaluated> results(spec.assertions.size());
    std::vector<bool> done(spec.assertions.size(), false);
    std::vector<std::string> errors;
    bool worldError = false;
    int64_t reached = 0;

    for (int64_t t = 0; t <= spec.steps; ++t)
    {
        if (needRestore)
            perTick.push_back(session->hashes());
        if (checkpoints.count(t))
            checkpoints[t] = session->checkpoint();
        for (size_t i = 0; i < spec.assertions.size(); ++i)
            if (spec.assertions[i].at == t && classOf(spec.assertions[i].kind) != Class::Determinism)
            {
                results[i] = evaluateRead(spec.assertions[i], *session);
                done[i] = true;
            }
        if (t == spec.steps)
            break;
        const Result r = session->step();
        if (!r)
        {
            errors.push_back(std::string(statusName(r.status)) + ": " + r.message);
            worldError = true;
            break;
        }
        reached = t + 1;
    }

    const Hashes finalHashes = session->hashes();
    int64_t totalSteps = reached;

    if (!worldError)
    {
        for (size_t i = 0; i < spec.assertions.size(); ++i)
        {
            const Assertion& a = spec.assertions[i];
            if (a.kind == Kind::ReplayMatches)
            {
                Result rr;
                auto again = Session::replay(session->history(), session->seatCount(),
                                             static_cast<uint64_t>(spec.steps), sceneBytes, hasScene, spec.systems, rr);
                totalSteps += spec.steps;
                if (!again)
                {
                    results[i].status = "fail";
                    results[i].detail = std::string("replay failed: ") + statusName(rr.status) + ": " + rr.message;
                }
                else
                {
                    const std::string diff = firstDifference(finalHashes, again->hashes());
                    results[i].status = diff.empty() ? "pass" : "fail";
                    if (!diff.empty())
                        results[i].detail = "replayed world differs at hash '" + diff + "'";
                }
                done[i] = true;
            }
            else if (a.kind == Kind::RestoreMatches)
            {
                Result rr;
                auto restored = Session::restore(checkpoints[a.at], sceneBytes, hasScene, spec.systems, rr);
                totalSteps += a.at;
                if (!restored)
                {
                    results[i].status = "fail";
                    results[i].detail = std::string("restore failed: ") + statusName(rr.status) + ": " + rr.message;
                }
                else
                {
                    results[i].status = "pass";
                    for (int64_t k = 0; k < a.restoreSteps; ++k)
                    {
                        const Result sr = restored->step();
                        ++totalSteps;
                        if (!sr)
                        {
                            results[i].status = "fail";
                            results[i].detail = "restored world failed at tick " + std::to_string(restored->tick()) +
                                                ": " + sr.message;
                            break;
                        }
                        const std::string diff =
                            firstDifference(perTick[static_cast<size_t>(a.at + k + 1)], restored->hashes());
                        if (!diff.empty())
                        {
                            results[i].status = "fail";
                            results[i].detail = "first difference at tick " + std::to_string(restored->tick()) +
                                                ", hash '" + diff + "'";
                            break;
                        }
                    }
                }
                done[i] = true;
            }
        }
    }

    // Verdict, in order of seriousness.
    Verdict verdict = Verdict::Pass;
    if (worldError)
        verdict = Verdict::Error;
    else
    {
        bool anyFail = false, anyUnsupported = false;
        for (size_t i = 0; i < spec.assertions.size(); ++i)
        {
            if (results[i].status == "fail")
                anyFail = true;
            if (results[i].status == "unsupported")
                anyUnsupported = true;
        }
        verdict = anyFail ? Verdict::Fail : anyUnsupported ? Verdict::Unsupported : Verdict::Pass;
    }

    Value report = Value::makeObject();
    report.set("format", Value::makeString("sim-verdict/1"));
    report.set("experiment", Value::makeString(spec.id));
    report.set("claim", Value::makeString(spec.claim));
    report.set("verdict", Value::makeString(verdictName(verdict)));
    report.set("scene", Value::makeString(mine));
    report.set("steps", Value::makeInt(reached));
    report.set("total_steps", Value::makeInt(totalSteps));
    report.set("hash", Value::makeString(hex64(finalHashes.state)));
    report.set("system_hashes", hashesJson(finalHashes));
    {
        // Moisture and energy at the end of the run, whatever the assertions asked about.
        Value m = Value::makeObject();
        for (const char* key : {"towel_mg", "air_mg", "glass_mg", "water_mg", "energy_mj", "exported_mg"})
        {
            const int64_t got = sim_world_measure(session->world(), key);
            m.set(key, got == std::numeric_limits<int64_t>::min() ? Value() : Value::makeInt(got));
        }
        report.set("measures", std::move(m));
    }
    Value list = Value::makeArray();
    int64_t counts[3] = {0, 0, 0};
    for (size_t i = 0; i < spec.assertions.size(); ++i)
    {
        const Assertion& a = spec.assertions[i];
        Value o = Value::makeObject();
        o.set("id", Value::makeString(a.id));
        o.set("evidence", Value::makeString(className(a.cls)));
        o.set("at", Value::makeInt(a.kind == Kind::ReplayMatches ? spec.steps : a.at));
        o.set("status", Value::makeString(done[i] ? results[i].status : std::string("not_run")));
        if (done[i] && results[i].status == "pass")
            ++counts[static_cast<int>(a.cls)];
        if (classOf(a.kind) != Class::Determinism)
        {
            o.set("op", Value::makeString(opName(a.op)));
            o.set("expected", a.valueIsInt ? Value::makeInt(a.valueInt) : Value::makeNumber(a.value));
            if (a.op == Op::Within)
                o.set("tolerance", Value::makeNumber(a.tolerance));
            if (results[i].observed.type != Value::Type::Null)
                o.set("observed", results[i].observed);
        }
        if (!results[i].detail.empty())
            o.set("detail", Value::makeString(results[i].detail));
        list.push(std::move(o));
    }
    report.set("assertions", std::move(list));
    Value ev = Value::makeObject();
    ev.set("determinism", Value::makeInt(counts[0]));
    ev.set("measured", Value::makeInt(counts[1]));
    ev.set("observed", Value::makeInt(counts[2]));
    report.set("evidence", std::move(ev));
    Value errs = Value::makeArray();
    for (const std::string& e : errors)
        errs.push(Value::makeString(e));
    report.set("errors", std::move(errs));

    Outcome out;
    out.verdict = verdict;
    out.report = std::move(report);
    return out;
}
} // namespace headless
