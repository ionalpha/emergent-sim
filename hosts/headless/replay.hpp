// Replay, checkpoints and restore, built only on the public C API.
//
// The library exposes no save format, so a checkpoint here is the canonical input history up to
// a tick plus the hashes the world must have there. Restoring creates a fresh world, replays the
// history and refuses the result unless the state hash and every system hash match. A restored
// world is therefore proven equal to the original, never assumed.
//
// Canonical order: events sort by (tick, kind, seat, seq). Delivery order never matters, so a
// shuffled or networked arrival gives the same history and the same state.
#pragma once

#include "json.hpp"
#include "sim/scene.h"
#include "sim/sim.h"

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace headless
{
// A content scene (content/scenes/<id>/scene.json and the props and materials it names): the
// route a game host takes, as opposed to a single bundle file. `files` point into `texts`.
struct ContentScene
{
    std::vector<std::string> texts;
    std::vector<SimContentFile> files;
    std::string id;
};
// From now on a session asked to use a scene builds its world from this content scene and ignores
// the scene bytes it is given. Pass null to go back to bundle files.
void useContentScene(std::shared_ptr<const ContentScene> scene);

constexpr uint32_t kCheckpointVersion = 1;
// Names the replay semantics (canonical order, limits, which calls an event makes). Bump it when
// any of them change, so old checkpoints are refused rather than replayed differently.
constexpr const char* kRulesTag = "headless-replay-1";

constexpr uint32_t kMaxSeats = 8;             // seat 0 is the world, so 7 characters
constexpr size_t kMaxEvents = 65'536;         // per session
constexpr uint32_t kMaxMovesPerTick = 4;      // per seat; only the highest seq counts
constexpr uint32_t kMaxShakesPerTick = 2;     // per seat; they add
constexpr uint32_t kMaxWipesPerTick = 1;      // per seat
constexpr uint32_t kMaxHobsPerTick = 1;       // per seat; the last queued counts, so one is enough
constexpr uint64_t kMaxTick = 1'000'000;      // furthest tick an event may name
constexpr uint32_t kKnownMoveFlags = 3u;      // SIM_MOVE_JUMP | SIM_MOVE_SPRINT

enum class EventKind : uint8_t
{
    Spawn = 0, // v = feet x, y, z. Binds the seat to a new character.
    Move = 1,  // v[0], v[1] = wish x, z; yaw; flags
    Shake = 2, // v[0] = strength
    Wipe = 3,  // the seat's character wipes; the library decides what that touches
    Hob = 4    // v[0] = 1 or 0: the seat's character switches the room's hob on or off
};

struct Event
{
    uint64_t tick = 0;      // applied immediately before the step that takes the world from tick to tick + 1
    uint32_t seat = 0;      // 0 is the world; 1.. are players
    uint32_t seq = 0;       // unique per seat, over the whole session
    EventKind kind = EventKind::Move;
    SimObjectId actor = 0;  // 0 means "this seat's own character" (or the world for seat 0); else it must match
    float v[3] = {0, 0, 0};
    float yaw = 0;
    uint32_t flags = 0;
};

enum class Status
{
    Ok = 0,
    BadArgument,      // non-finite value, unknown flag or kind, strength out of range
    UnknownSeat,
    WrongActor,       // the event names an actor the seat does not own
    NoCharacter,      // the seat has no character at that tick
    TickInPast,       // that tick has already been stepped
    TickTooFar,
    DuplicateSeq,
    LimitExceeded,    // per tick or per session
    WorldCreate,      // the world could not be created
    WorldRefused,     // the library refused a call the history says is valid
    WorldFailed,      // sim_world_ok reported the world unhealthy
    SpawnFailed,
    IncompatibleVersion,
    IncompatibleRules,
    SceneMismatch,
    BadCheckpoint,
    Mismatch          // a restored or replayed world differs from the recorded one
};

const char* statusName(Status s);

struct Result
{
    Status status = Status::Ok;
    std::string message; // empty on Ok
    explicit operator bool() const { return status == Status::Ok; }
};

// FNV-1a 64 over bytes; used for scene digests and nothing security related.
uint64_t digest64(const std::string& bytes);
std::string hex64(uint64_t v);

// Names of the systems whose private hashes are tracked. The library offers no way to list them.
const std::vector<std::string>& defaultSystems();

struct Hashes
{
    uint64_t state = 0;
    std::vector<std::pair<std::string, uint64_t>> systems; // in `systems` order given to the session
};

struct Checkpoint
{
    uint32_t version = kCheckpointVersion;
    std::string rules = kRulesTag;
    std::string sceneDigest; // hex; "default-room" when no scene file was used
    uint64_t tick = 0;
    Hashes hashes;
    uint32_t seats = 1;
    std::vector<Event> events; // applied history plus pending events, canonical order

    json::Value toJson() const;
    std::string toText() const { return json::write(toJson()); }
    // Checks the envelope only: version, rules and shape. Never touches a world.
    static Result fromText(const std::string& text, Checkpoint& out);
};

class Session
{
public:
    // `scene` empty uses the built-in default room. Otherwise the bytes go to sim_world_create_scene.
    static std::unique_ptr<Session> create(const std::string& scene, bool useScene,
                                           std::vector<std::string> systems, Result& result);
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    // Adds a seat and returns its number (1..kMaxSeats-1), or 0 if all are taken.
    uint32_t addSeat();
    uint32_t seatCount() const { return m_seats; }
    SimObjectId seatActor(uint32_t seat) const; // 0 until the seat's spawn has been applied

    // Validates and queues. Rejects without changing anything. Order of calls never changes the
    // outcome except which of two conflicting events is the one rejected.
    Result submit(const Event& e);

    // Call after the last submit: every queued move, shake or wipe by a player needs a spawn of that
    // seat at or before its tick, in whatever order the events arrived. NoCharacter names the first
    // offender in canonical order.
    Result validate() const;

    // Applies this tick's events in canonical order, steps once, checks world health.
    Result step();
    Result advance(uint64_t steps);

    uint64_t tick() const { return m_tick; }
    SimWorld* world() { return m_world; }
    const SimWorld* world() const { return m_world; }
    Hashes hashes() const;
    const std::vector<std::string>& systems() const { return m_systems; }

    // Applied history plus pending events, canonical order.
    std::vector<Event> history() const;

    Checkpoint checkpoint() const;

    // Builds a fresh world, replays `cp` to its tick, and verifies the hashes. On Mismatch the
    // message names the first system whose hash differs.
    static std::unique_ptr<Session> restore(const Checkpoint& cp, const std::string& scene, bool useScene,
                                            std::vector<std::string> systems, Result& result);

    // Builds a session and replays `events` for `ticks` steps (events beyond stay pending).
    static std::unique_ptr<Session> replay(const std::vector<Event>& events, uint32_t seats, uint64_t ticks,
                                           const std::string& scene, bool useScene,
                                           std::vector<std::string> systems, Result& result);

    std::string sceneDigest() const { return m_sceneDigest; }

private:
    Session() = default;

    using Key = std::tuple<uint64_t, uint8_t, uint32_t, uint32_t>; // tick, kind, seat, seq

    Result applyTick();

    SimWorld* m_world = nullptr;
    std::string m_sceneDigest;
    std::vector<std::string> m_systems;
    uint64_t m_tick = 0;
    uint32_t m_seats = 1;
    std::vector<SimObjectId> m_seatActor;       // index = seat
    std::vector<uint64_t> m_spawnTick;          // tick of the seat's spawn event; max if none
    bool m_failed = false;                      // a step failed; nothing more is accepted
    std::map<Key, Event> m_pending;
    std::set<std::pair<uint32_t, uint32_t>> m_seen; // (seat, seq)
    std::vector<Event> m_applied;
};

// First difference between two hash sets: "" if equal, else "state" or the system name.
std::string firstDifference(const Hashes& a, const Hashes& b);
} // namespace headless
