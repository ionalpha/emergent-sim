#include "replay.hpp"

#include "sim/characters.h"
#include "sim/heater.h"
#include "sim/rigid_bodies.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace headless
{
namespace
{
constexpr uint64_t kNoTick = std::numeric_limits<uint64_t>::max();

Result fail(Status s, std::string msg)
{
    Result r;
    r.status = s;
    r.message = std::move(msg);
    return r;
}

bool finite(float f) { return std::isfinite(f); }

const char* kindName(EventKind k)
{
    switch (k)
    {
    case EventKind::Spawn: return "spawn";
    case EventKind::Move: return "move";
    case EventKind::Shake: return "shake";
    case EventKind::Wipe: return "wipe";
    case EventKind::Hob: return "hob";
    }
    return "?";
}

bool parseHex64(const std::string& s, uint64_t& out)
{
    if (s.size() != 16)
        return false;
    uint64_t v = 0;
    for (const char c : s)
    {
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= static_cast<uint64_t>(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= static_cast<uint64_t>(c - 'a' + 10);
        else
            return false;
    }
    out = v;
    return true;
}
} // namespace

const char* statusName(Status s)
{
    switch (s)
    {
    case Status::Ok: return "ok";
    case Status::BadArgument: return "bad_argument";
    case Status::UnknownSeat: return "unknown_seat";
    case Status::WrongActor: return "wrong_actor";
    case Status::NoCharacter: return "no_character";
    case Status::TickInPast: return "tick_in_past";
    case Status::TickTooFar: return "tick_too_far";
    case Status::DuplicateSeq: return "duplicate_seq";
    case Status::LimitExceeded: return "limit_exceeded";
    case Status::WorldCreate: return "world_create";
    case Status::WorldRefused: return "world_refused";
    case Status::WorldFailed: return "world_failed";
    case Status::SpawnFailed: return "spawn_failed";
    case Status::IncompatibleVersion: return "incompatible_version";
    case Status::IncompatibleRules: return "incompatible_rules";
    case Status::SceneMismatch: return "scene_mismatch";
    case Status::BadCheckpoint: return "bad_checkpoint";
    case Status::Mismatch: return "mismatch";
    }
    return "?";
}

uint64_t digest64(const std::string& bytes)
{
    uint64_t h = 1469598103934665603ull;
    for (const unsigned char c : bytes)
    {
        h ^= c;
        h *= 1099511628211ull;
    }
    return h;
}

std::string hex64(uint64_t v)
{
    char buf[17];
    std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(v));
    return buf;
}

std::vector<std::string> enumerateSystems(const SimWorld* world)
{
    std::vector<std::string> names;
    // The library lists its systems in step order and ends the list with NULL. The cap only guards a broken list.
    for (size_t i = 0; i < 256; ++i)
    {
        const char* name = sim_world_system_name(world, i);
        if (!name)
            break;
        names.emplace_back(name);
    }
    return names;
}

std::string firstDifference(const Hashes& a, const Hashes& b)
{
    // Systems first: a system hash names where the divergence is, the whole-world hash only says it exists.
    for (const auto& [name, hash] : a.systems)
    {
        bool found = false;
        for (const auto& other : b.systems)
        {
            if (other.first != name)
                continue;
            found = true;
            if (other.second != hash)
                return name;
        }
        if (!found)
            return name;
    }
    if (a.state != b.state)
        return "state";
    return "";
}

// ---- Checkpoint --------------------------------------------------------------------------------

json::Value Checkpoint::toJson() const
{
    using json::Value;
    Value root = Value::makeObject();
    root.set("format", Value::makeString("sim-checkpoint"));
    root.set("version", Value::makeInt(version));
    root.set("rules", Value::makeString(rules));
    root.set("scene", Value::makeString(sceneDigest));
    root.set("tick", Value::makeInt(static_cast<int64_t>(tick)));
    root.set("state_hash", Value::makeString(hex64(hashes.state)));
    Value sys = Value::makeObject();
    for (const auto& [name, hash] : hashes.systems)
        sys.set(name, Value::makeString(hex64(hash)));
    root.set("system_hashes", std::move(sys));
    root.set("seats", Value::makeInt(seats));
    Value list = Value::makeArray();
    for (const Event& e : events)
    {
        Value o = Value::makeObject();
        o.set("tick", Value::makeInt(static_cast<int64_t>(e.tick)));
        o.set("seat", Value::makeInt(e.seat));
        o.set("seq", Value::makeInt(e.seq));
        o.set("kind", Value::makeInt(static_cast<int64_t>(e.kind)));
        o.set("actor", Value::makeInt(e.actor));
        Value v = Value::makeArray();
        for (const float f : e.v)
            v.push(Value::makeNumber(static_cast<double>(f)));
        o.set("v", std::move(v));
        o.set("yaw", Value::makeNumber(static_cast<double>(e.yaw)));
        o.set("flags", Value::makeInt(e.flags));
        list.push(std::move(o));
    }
    root.set("events", std::move(list));
    return root;
}

Result Checkpoint::fromText(const std::string& text, Checkpoint& out)
{
    using json::Value;
    Value root;
    std::string err;
    if (!json::parse(text, root, err))
        return fail(Status::BadCheckpoint, "checkpoint is not valid JSON: " + err);
    if (root.type != Value::Type::Object)
        return fail(Status::BadCheckpoint, "checkpoint is not a JSON object");

    const Value* format = root.find("format");
    if (!format || format->type != Value::Type::String || format->s != "sim-checkpoint")
        return fail(Status::BadCheckpoint, "not a sim-checkpoint file");
    const Value* ver = root.find("version");
    if (!ver || ver->type != Value::Type::Int)
        return fail(Status::BadCheckpoint, "checkpoint has no integer version");
    if (ver->i != static_cast<int64_t>(kCheckpointVersion))
        return fail(Status::IncompatibleVersion, "checkpoint version " + std::to_string(ver->i) +
                                                     " is not supported; this build reads version " +
                                                     std::to_string(kCheckpointVersion));
    const Value* rules = root.find("rules");
    if (!rules || rules->type != Value::Type::String)
        return fail(Status::BadCheckpoint, "checkpoint has no rules tag");
    if (rules->s != kRulesTag)
        return fail(Status::IncompatibleRules, "checkpoint was recorded under rules '" + rules->s +
                                                   "'; this build replays '" + kRulesTag + "'");

    Checkpoint cp;
    const Value* scene = root.find("scene");
    const Value* tick = root.find("tick");
    const Value* state = root.find("state_hash");
    const Value* sys = root.find("system_hashes");
    const Value* seats = root.find("seats");
    const Value* events = root.find("events");
    if (!scene || scene->type != Value::Type::String)
        return fail(Status::BadCheckpoint, "checkpoint field 'scene' is missing or not a string");
    if (!tick || tick->type != Value::Type::Int || tick->i < 0)
        return fail(Status::BadCheckpoint, "checkpoint field 'tick' is missing or not a non-negative integer");
    if (!state || state->type != Value::Type::String || !parseHex64(state->s, cp.hashes.state))
        return fail(Status::BadCheckpoint, "checkpoint field 'state_hash' is not 16 hex digits");
    if (!sys || sys->type != Value::Type::Object)
        return fail(Status::BadCheckpoint, "checkpoint field 'system_hashes' is missing or not an object");
    if (!seats || seats->type != Value::Type::Int || seats->i < 1 || seats->i > static_cast<int64_t>(kMaxSeats))
        return fail(Status::BadCheckpoint, "checkpoint field 'seats' is missing or out of range");
    if (!events || events->type != Value::Type::Array)
        return fail(Status::BadCheckpoint, "checkpoint field 'events' is missing or not an array");
    if (events->items.size() > kMaxEvents)
        return fail(Status::BadCheckpoint, "checkpoint has more events than a session accepts");

    cp.sceneDigest = scene->s;
    cp.tick = static_cast<uint64_t>(tick->i);
    cp.seats = static_cast<uint32_t>(seats->i);
    for (const auto& m : sys->members)
    {
        uint64_t h = 0;
        if (m.second.type != Value::Type::String || !parseHex64(m.second.s, h))
            return fail(Status::BadCheckpoint, "system hash '" + m.first + "' is not 16 hex digits");
        cp.hashes.systems.emplace_back(m.first, h);
    }
    for (size_t i = 0; i < events->items.size(); ++i)
    {
        const Value& o = events->items[i];
        const std::string at = "event " + std::to_string(i) + ": ";
        if (o.type != Value::Type::Object)
            return fail(Status::BadCheckpoint, at + "not an object");
        auto intField = [&](const char* key, int64_t lo, int64_t hi, int64_t& v) {
            const Value* f = o.find(key);
            if (!f || f->type != Value::Type::Int || f->i < lo || f->i > hi)
                return false;
            v = f->i;
            return true;
        };
        int64_t t = 0, seat = 0, seq = 0, kind = 0, actor = 0, flags = 0;
        if (!intField("tick", 0, static_cast<int64_t>(kMaxTick), t) ||
            !intField("seat", 0, static_cast<int64_t>(kMaxSeats) - 1, seat) ||
            !intField("seq", 0, 0xFFFFFFFFll, seq) || !intField("kind", 0, 3, kind) ||
            !intField("actor", 0, 0xFFFFFFFFll, actor) || !intField("flags", 0, 0xFFFFFFFFll, flags))
            return fail(Status::BadCheckpoint, at + "a field is missing or out of range");
        const Value* v = o.find("v");
        const Value* yaw = o.find("yaw");
        if (!v || v->type != Value::Type::Array || v->items.size() != 3 || !yaw || !yaw->isNumber())
            return fail(Status::BadCheckpoint, at + "'v' or 'yaw' is malformed");
        Event e;
        e.tick = static_cast<uint64_t>(t);
        e.seat = static_cast<uint32_t>(seat);
        e.seq = static_cast<uint32_t>(seq);
        e.kind = static_cast<EventKind>(kind);
        e.actor = static_cast<SimObjectId>(actor);
        e.flags = static_cast<uint32_t>(flags);
        for (size_t k = 0; k < 3; ++k)
        {
            if (!v->items[k].isNumber())
                return fail(Status::BadCheckpoint, at + "'v' holds a non-number");
            e.v[k] = static_cast<float>(v->items[k].asDouble());
        }
        e.yaw = static_cast<float>(yaw->asDouble());
        cp.events.push_back(e);
    }
    out = std::move(cp);
    return Result();
}

// ---- Session -----------------------------------------------------------------------------------

// The room a session runs in when no scene file is given: the shipped water room without its
// wet pane. Kept here, as bytes, so the headless library needs no file to start.
constexpr char kDefaultRoom[] = R"JSON({
  "id": "default_room",
  "name": "The room",
  "version": 1,
  "grid": { "cells": [16, 10, 12], "cell_size_m": 0.25 },
  "heat": {
    "ambient_c": 16,
    "conductivity": 1,
    "divisor": 8,
    "source": { "cell": [3, 1, 0], "amount_c": 0.5 }
  },
  "air": { "humidity_permille": 600, "open": false, "export_permille": 0 },
  "limits": { "max_bodies": 1024 },
  "materials": [
    { "id": "concrete", "density_kg_m3": 2400, "specific_heat_j_kg_k": 880 },
    { "id": "steel", "density_kg_m3": 7850, "specific_heat_j_kg_k": 490 },
    { "id": "towel_cotton", "density_kg_m3": 300, "specific_heat_j_kg_k": 1300, "capacity_mg": 400000, "rate_mg_per_step": 40, "wipes": true },
    { "id": "paper", "density_kg_m3": 800, "specific_heat_j_kg_k": 1400, "capacity_mg": 20000, "rate_mg_per_step": 4 },
    { "id": "wood", "density_kg_m3": 700, "specific_heat_j_kg_k": 1700 },
    { "id": "glass", "density_kg_m3": 2500, "specific_heat_j_kg_k": 840, "capacity_mg": 50000, "rate_mg_per_step": 20, "film": true, "surface_c": 5 }
  ],
  "props": [
    { "id": "floor", "kind": "room", "material": "concrete", "half": [2.1, 0.1, 1.6], "at": [2, -0.1, 1.5], "static": true },
    { "id": "ceiling", "kind": "room", "material": "concrete", "half": [2.1, 0.1, 1.6], "at": [2, 2.6, 1.5], "static": true },
    { "id": "wall_west", "kind": "room", "material": "concrete", "half": [0.1, 1.25, 1.5], "at": [-0.1, 1.25, 1.5], "static": true },
    { "id": "wall_east", "kind": "room", "material": "concrete", "half": [0.1, 1.25, 1.5], "at": [4.1, 1.25, 1.5], "static": true },
    { "id": "wall_north", "kind": "room", "material": "concrete", "half": [2, 1.25, 0.1], "at": [2, 1.25, -0.1], "static": true },
    { "id": "wall_south", "kind": "room", "material": "concrete", "half": [2, 1.25, 0.1], "at": [2, 1.25, 3.1], "static": true },
    { "id": "radiator", "kind": "radiator", "material": "steel", "half": [0.4, 0.3, 0.05], "at": [0.875, 0.375, 0.125], "static": true, "initial_c": 60 },
    { "id": "towel", "kind": "towel", "material": "towel_cotton", "half": [0.35, 0.02, 0.25], "at": [1, 1.4, 0.6], "axis": [0, 0, 1], "angle_rad": 0.3 },
    { "id": "photograph", "kind": "photograph", "material": "paper", "half": [0.1, 0.01, 0.075], "at": [2.6, 1.2, 0.8], "axis": [1, 0, 0], "angle_rad": 0.5 },
    { "id": "crate_0", "kind": "crate", "material": "wood", "half": [0.15, 0.15, 0.15], "at": [1.6, 0.4, 1.4] },
    { "id": "crate_1", "kind": "crate", "material": "wood", "half": [0.15, 0.15, 0.15], "at": [1.95, 0.7, 1.6], "axis": [0, 1, 0], "angle_rad": 0.4 },
    { "id": "crate_2", "kind": "crate", "material": "wood", "half": [0.15, 0.15, 0.15], "at": [2.3, 1, 1.4], "axis": [0, 1, 0], "angle_rad": 0.8 },
    { "id": "crate_3", "kind": "crate", "material": "wood", "half": [0.15, 0.15, 0.15], "at": [1.6, 1.3, 1.6], "axis": [0, 1, 0], "angle_rad": 1.2 },
    { "id": "crate_4", "kind": "crate", "material": "wood", "half": [0.15, 0.15, 0.15], "at": [1.95, 1.6, 1.4], "axis": [0, 1, 0], "angle_rad": 1.6 },
    { "id": "crate_5", "kind": "crate", "material": "wood", "half": [0.15, 0.15, 0.15], "at": [2.3, 1.9, 1.6], "axis": [0, 1, 0], "angle_rad": 2 }
  ]
}
)JSON";

namespace
{
std::shared_ptr<const ContentScene> g_contentScene;

SimWorld* createWorld(const std::string& scene)
{
    if (!g_contentScene)
        return sim_world_create_scene(scene.data(), scene.size());
    char message[256];
    SimScene* loaded = sim_scene_load(g_contentScene->files.data(), g_contentScene->files.size(),
                                      g_contentScene->id.c_str(), message, sizeof message);
    if (!loaded)
        return nullptr;
    const SimWorldDesc desc = sim_scene_world_desc(loaded);
    SimWorld* world = sim_world_create(&desc);
    sim_scene_destroy(loaded);
    return world;
}
} // namespace

void useContentScene(std::shared_ptr<const ContentScene> scene) { g_contentScene = std::move(scene); }

Session::~Session() { sim_world_destroy(m_world); }

std::unique_ptr<Session> Session::create(const std::string& scene, bool useScene, std::vector<std::string> systems,
                                         Result& result)
{
    std::unique_ptr<Session> s(new Session());
    if (useScene)
    {
        s->m_world = createWorld(scene);
        // The library's own digest of the world the bytes describe, so formatting never matters.
        s->m_sceneDigest = hex64(sim_world_state_hash(s->m_world));
    }
    else
    {
        s->m_world = sim_world_create_scene(kDefaultRoom, sizeof kDefaultRoom - 1);
        s->m_sceneDigest = "default-room";
    }
    if (!s->m_world)
    {
        result = fail(Status::WorldCreate, useScene ? "the library refused the scene" : "the default room was refused");
        return nullptr;
    }
    if (!sim_world_ok(s->m_world))
    {
        result = fail(Status::WorldFailed, "the world reports a failure straight after creation");
        return nullptr;
    }
    s->m_systems = systems.empty() ? enumerateSystems(s->m_world) : std::move(systems);
    s->m_seatActor.assign(kMaxSeats, SIM_NO_OBJECT);
    s->m_spawnTick.assign(kMaxSeats, kNoTick);
    result = Result();
    return s;
}

uint32_t Session::addSeat()
{
    if (m_seats >= kMaxSeats)
        return 0;
    return m_seats++;
}

SimObjectId Session::seatActor(uint32_t seat) const { return seat < m_seatActor.size() ? m_seatActor[seat] : 0; }

Result Session::submit(const Event& e)
{
    if (m_failed)
        return fail(Status::WorldFailed, "the session has failed and accepts nothing more");
    if (static_cast<uint8_t>(e.kind) > static_cast<uint8_t>(EventKind::Hob))
        return fail(Status::BadArgument, "unknown event kind");
    const std::string what = std::string(kindName(e.kind)) + " (seat " + std::to_string(e.seat) + ", seq " +
                             std::to_string(e.seq) + ", tick " + std::to_string(e.tick) + "): ";
    if (e.seat >= m_seats)
        return fail(Status::UnknownSeat, what + "no such seat");
    if (e.tick > kMaxTick)
        return fail(Status::TickTooFar, what + "tick is beyond " + std::to_string(kMaxTick));
    if (e.tick < m_tick)
        return fail(Status::TickInPast, what + "world is already at tick " + std::to_string(m_tick));
    if (m_seen.count({e.seat, e.seq}))
        return fail(Status::DuplicateSeq, what + "this seat already used that sequence number");
    if (m_applied.size() + m_pending.size() >= kMaxEvents)
        return fail(Status::LimitExceeded, what + "session already holds " + std::to_string(kMaxEvents) + " events");

    const uint8_t kind = static_cast<uint8_t>(e.kind);
    uint32_t sameKind = 0;
    float strengthSum = 0.0f;
    for (auto it = m_pending.lower_bound(Key{e.tick, kind, e.seat, 0});
         it != m_pending.end() && std::get<0>(it->first) == e.tick && std::get<1>(it->first) == kind &&
         std::get<2>(it->first) == e.seat;
         ++it)
    {
        ++sameKind;
        strengthSum += it->second.v[0];
    }

    // Whether the seat has a body by this tick is not checked here: a spawn may arrive after the
    // moves that depend on it. validate() checks it once everything is in, and a step refuses
    // an event whose seat still has no body.

    if (e.kind != EventKind::Spawn && e.actor != SIM_NO_OBJECT && e.actor != m_seatActor[e.seat])
        return fail(Status::WrongActor, what + "actor " + std::to_string(e.actor) + " does not belong to this seat");

    switch (e.kind)
    {
    case EventKind::Spawn:
        if (e.seat == 0)
            return fail(Status::BadArgument, what + "the world seat has no body");
        if (e.actor != SIM_NO_OBJECT)
            return fail(Status::WrongActor, what + "a spawn cannot name its actor in advance");
        if (!finite(e.v[0]) || !finite(e.v[1]) || !finite(e.v[2]))
            return fail(Status::BadArgument, what + "position is not finite");
        if (m_spawnTick[e.seat] != kNoTick || m_seatActor[e.seat] != SIM_NO_OBJECT)
            return fail(Status::LimitExceeded, what + "the seat already has a character");
        break;
    case EventKind::Move:
        if (e.seat == 0)
            return fail(Status::WrongActor, what + "the world has no body to move");
        if (!finite(e.v[0]) || !finite(e.v[1]) || !finite(e.yaw))
            return fail(Status::BadArgument, what + "a value is not finite");
        if ((e.flags & ~kKnownMoveFlags) != 0)
            return fail(Status::BadArgument, what + "unknown move flags");
        if (sameKind >= kMaxMovesPerTick)
            return fail(Status::LimitExceeded, what + "more than " + std::to_string(kMaxMovesPerTick) +
                                                   " moves for this seat in one tick");
        break;
    case EventKind::Shake:
        if (!finite(e.v[0]) || e.v[0] < 0.0f || e.v[0] > SIM_SHAKE_MAX_STRENGTH)
            return fail(Status::BadArgument, what + "strength is outside 0.." + std::to_string(SIM_SHAKE_MAX_STRENGTH));
        if (sameKind >= kMaxShakesPerTick)
            return fail(Status::LimitExceeded, what + "more than " + std::to_string(kMaxShakesPerTick) +
                                                   " shakes for this seat in one tick");
        if (strengthSum + e.v[0] > SIM_SHAKE_MAX_STRENGTH)
            return fail(Status::LimitExceeded, what + "shakes in one tick would add up past the maximum strength");
        break;
    case EventKind::Wipe:
        if (e.seat == 0)
            return fail(Status::WrongActor, what + "the world has no body to wipe with");
        if (sameKind >= kMaxWipesPerTick)
            return fail(Status::LimitExceeded, what + "more than one wipe for this seat in one tick");
        break;
    case EventKind::Hob:
        if (e.seat == 0)
            return fail(Status::WrongActor, what + "the world has no hand to reach a hob with");
        if (e.v[0] != 0.0f && e.v[0] != 1.0f)
            return fail(Status::BadArgument, what + "a hob is switched on (1) or off (0)");
        if (sameKind >= kMaxHobsPerTick)
            return fail(Status::LimitExceeded, what + "more than one hob switch for this seat in one tick");
        break;
    }

    m_seen.insert({e.seat, e.seq});
    m_pending.emplace(Key{e.tick, kind, e.seat, e.seq}, e);
    if (e.kind == EventKind::Spawn)
        m_spawnTick[e.seat] = e.tick;
    return Result();
}

Result Session::validate() const
{
    for (const auto& kv : m_pending)
    {
        const Event& e = kv.second;
        if (e.kind == EventKind::Spawn || e.seat == 0)
            continue;
        const bool hasBody = m_seatActor[e.seat] != SIM_NO_OBJECT ||
                             (m_spawnTick[e.seat] != kNoTick && m_spawnTick[e.seat] <= e.tick);
        if (!hasBody)
            return fail(Status::NoCharacter, std::string(kindName(e.kind)) + " (seat " + std::to_string(e.seat) +
                                                 ", seq " + std::to_string(e.seq) + ", tick " +
                                                 std::to_string(e.tick) + "): the seat has no character at that tick");
    }
    return Result();
}

Result Session::applyTick()
{
    std::vector<Event> now;
    for (auto it = m_pending.begin(); it != m_pending.end() && std::get<0>(it->first) == m_tick;
         it = m_pending.erase(it))
        now.push_back(it->second);

    for (size_t i = 0; i < now.size(); ++i)
    {
        Event& e = now[i];
        const std::string what = std::string(kindName(e.kind)) + " at tick " + std::to_string(m_tick) + " (seat " +
                                 std::to_string(e.seat) + "): ";
        if (e.kind != EventKind::Spawn && e.seat != 0 && m_seatActor[e.seat] == SIM_NO_OBJECT)
            return fail(Status::NoCharacter, what + "the seat has no character");
        switch (e.kind)
        {
        case EventKind::Spawn:
        {
            const SimObjectId id = sim_world_add_character(m_world, e.v);
            if (id == SIM_NO_OBJECT)
                return fail(Status::SpawnFailed, what + "the library refused the character");
            m_seatActor[e.seat] = id;
            e.actor = id;
            break;
        }
        case EventKind::Move:
        {
            e.actor = m_seatActor[e.seat];
            bool shadowed = false; // a later move by the same seat in this tick replaces this one
            for (size_t k = i + 1; k < now.size(); ++k)
                if (now[k].kind == EventKind::Move && now[k].seat == e.seat)
                    shadowed = true;
            if (shadowed)
                break;
            SimCharacterInput in{};
            in.move_x = e.v[0];
            in.move_z = e.v[1];
            in.yaw = e.yaw;
            in.flags = e.flags;
            if (sim_world_input_character(m_world, e.actor, &in) != 1)
                return fail(Status::WorldRefused, what + "sim_world_input_character refused it");
            break;
        }
        case EventKind::Shake:
            e.actor = e.seat == 0 ? SIM_NO_OBJECT : m_seatActor[e.seat];
            if (sim_world_input_shake(m_world, e.actor, e.v[0]) != 1)
                return fail(Status::WorldRefused, what + "sim_world_input_shake refused it");
            break;
        case EventKind::Wipe:
            e.actor = m_seatActor[e.seat];
            if (sim_world_wipe(m_world, e.actor) < 0)
                return fail(Status::WorldRefused, what + "sim_world_wipe refused it");
            break;
        case EventKind::Hob:
        {
            e.actor = m_seatActor[e.seat];
            SimObjectId hob = SIM_NO_OBJECT; // the room's first hob, by prop id
            const int32_t count = sim_world_object_count(m_world);
            for (int32_t o = 0; o < count && hob == SIM_NO_OBJECT; ++o)
            {
                const char* prop = sim_world_object_prop(m_world, o);
                SimObjectInfo info{};
                if (prop && std::string(prop) == "hob" && sim_world_object_info(m_world, o, &info))
                    hob = info.id;
            }
            if (hob == SIM_NO_OBJECT)
                return fail(Status::WorldRefused, what + "the world has no hob");
            if (sim_world_input_heater(m_world, e.actor, hob, e.v[0] == 1.0f ? 1 : 0) != 1)
                return fail(Status::WorldRefused, what + "sim_world_input_heater refused it");
            break;
        }
        }
    }
    for (const Event& e : now)
        m_applied.push_back(e);
    return Result();
}

Result Session::step()
{
    if (m_failed)
        return fail(Status::WorldFailed, "the session has failed and cannot step");
    Result r = applyTick();
    if (!r)
    {
        m_failed = true;
        return r;
    }
    sim_world_step(m_world);
    ++m_tick;
    if (!sim_world_ok(m_world))
    {
        m_failed = true;
        return fail(Status::WorldFailed, "sim_world_ok reports a failure after tick " + std::to_string(m_tick));
    }
    return Result();
}

Result Session::advance(uint64_t steps)
{
    for (uint64_t i = 0; i < steps; ++i)
    {
        Result r = step();
        if (!r)
            return r;
    }
    return Result();
}

Hashes Session::hashes() const
{
    Hashes h;
    h.state = sim_world_state_hash(m_world);
    for (const std::string& name : m_systems)
        h.systems.emplace_back(name, sim_world_system_hash(m_world, name.c_str()));
    return h;
}

std::vector<Event> Session::history() const
{
    std::vector<Event> all = m_applied;
    for (const auto& kv : m_pending)
        all.push_back(kv.second);
    return all;
}

Checkpoint Session::checkpoint() const
{
    Checkpoint cp;
    cp.sceneDigest = m_sceneDigest;
    cp.tick = m_tick;
    cp.hashes = hashes();
    cp.seats = m_seats;
    cp.events = history();
    return cp;
}

std::unique_ptr<Session> Session::replay(const std::vector<Event>& events, uint32_t seats, uint64_t ticks,
                                         const std::string& scene, bool useScene, std::vector<std::string> systems,
                                         Result& result)
{
    if (seats < 1 || seats > kMaxSeats || ticks > kMaxTick || events.size() > kMaxEvents)
    {
        result = fail(Status::BadCheckpoint, "seat count, tick or event count is out of range");
        return nullptr;
    }
    auto s = create(scene, useScene, std::move(systems), result);
    if (!s)
        return nullptr;
    while (s->m_seats < seats)
        s->addSeat();

    std::vector<SimObjectId> expected(kMaxSeats, SIM_NO_OBJECT);
    for (size_t i = 0; i < events.size(); ++i)
    {
        Event e = events[i];
        // Recorded actor ids are results, not inputs: the replay assigns its own and compares below.
        if (e.kind == EventKind::Spawn && e.seat < kMaxSeats)
            expected[e.seat] = e.actor;
        e.actor = SIM_NO_OBJECT;
        const Result r = s->submit(e);
        if (!r)
        {
            result = fail(Status::BadCheckpoint, "event " + std::to_string(i) + " is not valid: " + r.message);
            return nullptr;
        }
    }
    result = s->advance(ticks);
    if (!result)
        return nullptr;
    for (uint32_t seat = 1; seat < seats; ++seat)
        if (expected[seat] != SIM_NO_OBJECT && s->m_seatActor[seat] != SIM_NO_OBJECT &&
            s->m_seatActor[seat] != expected[seat])
        {
            result = fail(Status::Mismatch, "seat " + std::to_string(seat) + " got character id " +
                                                std::to_string(s->m_seatActor[seat]) + " but the record has " +
                                                std::to_string(expected[seat]));
            return nullptr;
        }
    return s;
}

std::unique_ptr<Session> Session::restore(const Checkpoint& cp, const std::string& scene, bool useScene,
                                          std::vector<std::string> systems, Result& result)
{
    if (cp.version != kCheckpointVersion)
    {
        result = fail(Status::IncompatibleVersion, "checkpoint version " + std::to_string(cp.version) +
                                                       " is not supported; this build reads version " +
                                                       std::to_string(kCheckpointVersion));
        return nullptr;
    }
    if (cp.rules != kRulesTag)
    {
        result = fail(Status::IncompatibleRules, "checkpoint was recorded under rules '" + cp.rules +
                                                     "'; this build replays '" + kRulesTag + "'");
        return nullptr;
    }
    {
        Result probeResult;
        auto probe = create(scene, useScene, {}, probeResult);
        if (!probe)
        {
            result = probeResult;
            return nullptr;
        }
        if (cp.sceneDigest != probe->sceneDigest())
        {
            result = fail(Status::SceneMismatch, "checkpoint is for scene " + cp.sceneDigest + " but this world is " +
                                                     probe->sceneDigest());
            return nullptr;
        }
    }
    if (cp.tick > kMaxTick)
    {
        result = fail(Status::BadCheckpoint, "checkpoint tick is beyond " + std::to_string(kMaxTick));
        return nullptr;
    }
    if (!cp.hashes.systems.empty())
    {
        systems.clear();
        for (const auto& kv : cp.hashes.systems)
            systems.push_back(kv.first);
    }
    auto s = replay(cp.events, cp.seats, cp.tick, scene, useScene, std::move(systems), result);
    if (!s)
        return nullptr;
    const Hashes rebuilt = s->hashes();
    Hashes recorded = cp.hashes;
    if (recorded.systems.empty())
        recorded.systems = rebuilt.systems; // nothing recorded to compare per system
    const std::string diff = firstDifference(recorded, rebuilt);
    if (!diff.empty())
    {
        result = fail(Status::Mismatch, "rebuilt world differs from the checkpoint at tick " + std::to_string(cp.tick) +
                                            "; first differing hash: " + diff);
        return nullptr;
    }
    result = Result();
    return s;
}
} // namespace headless
