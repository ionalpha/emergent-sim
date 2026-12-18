// Tests of replay, versioned checkpoints and the experiment runner. They drive the world only
// through the public C API and the headless host's own library.

#include "experiment.hpp"
#include "json.hpp"
#include "replay.hpp"
#include "sim/characters.h"
#include "sim/rigid_bodies.h"
#include "sim/sim.h"

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

using namespace headless;

namespace
{
Event spawn(uint32_t seat, uint32_t seq, uint64_t tick, float x, float y, float z)
{
    Event e;
    e.kind = EventKind::Spawn;
    e.seat = seat;
    e.seq = seq;
    e.tick = tick;
    e.v[0] = x;
    e.v[1] = y;
    e.v[2] = z;
    return e;
}

Event move(uint32_t seat, uint32_t seq, uint64_t tick, float x, float z, uint32_t flags = 0)
{
    Event e;
    e.kind = EventKind::Move;
    e.seat = seat;
    e.seq = seq;
    e.tick = tick;
    e.v[0] = x;
    e.v[1] = z;
    e.flags = flags;
    return e;
}

Event shake(uint32_t seat, uint32_t seq, uint64_t tick, float strength)
{
    Event e;
    e.kind = EventKind::Shake;
    e.seat = seat;
    e.seq = seq;
    e.tick = tick;
    e.v[0] = strength;
    return e;
}

// One player walking, jumping and shaking the room: bodies are in motion from tick 100 on.
std::vector<Event> script()
{
    std::vector<Event> ev;
    uint32_t seq = 0;
    ev.push_back(spawn(1, seq++, 0, 1.0f, 0.05f, 2.4f));
    for (uint64_t t = 0; t < 250; ++t)
        ev.push_back(move(1, seq++, t, t < 120 ? 0.0f : 1.0f, t < 120 ? -1.0f : 0.0f, t == 60 ? SIM_MOVE_JUMP : 0));
    ev.push_back(shake(1, seq++, 100, 6.0f));
    ev.push_back(shake(0, seq++, 300, 3.0f)); // the world itself
    return ev;
}

std::unique_ptr<Session> fresh()
{
    Result r;
    auto s = Session::create("", false, {}, r);
    REQUIRE_MESSAGE(r, r.message);
    REQUIRE(s);
    REQUIRE(s->addSeat() == 1);
    return s;
}

void submitAll(Session& s, const std::vector<Event>& ev)
{
    for (const Event& e : ev)
    {
        const Result r = s.submit(e);
        REQUIRE_MESSAGE(r, r.message);
    }
}

bool sameHistory(const std::vector<Event>& a, const std::vector<Event>& b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (a[i].tick != b[i].tick || a[i].seat != b[i].seat || a[i].seq != b[i].seq || a[i].kind != b[i].kind ||
            a[i].v[0] != b[i].v[0] || a[i].v[1] != b[i].v[1] || a[i].v[2] != b[i].v[2] || a[i].flags != b[i].flags)
            return false;
    return true;
}

// Deterministic shuffle without <random> distribution differences between standard libraries.
void shuffle(std::vector<Event>& ev, uint64_t seed)
{
    for (size_t i = ev.size(); i > 1; --i)
    {
        seed = seed * 6364136223846793005ull + 1442695040888963407ull;
        std::swap(ev[i - 1], ev[(seed >> 33) % i]);
    }
}
} // namespace

// ---- JSON ---------------------------------------------------------------------------------------

TEST_CASE("json: parses, writes and rejects hostile input")
{
    json::Value v;
    std::string err;
    REQUIRE(json::parse(R"({"a":[1,2.5,"x",true,null],"b":{"c":-7}})", v, err));
    REQUIRE(v.find("a")->items.size() == 5);
    CHECK(v.find("a")->items[0].type == json::Value::Type::Int);
    CHECK(v.find("a")->items[1].type == json::Value::Type::Number);
    CHECK(v.find("b")->find("c")->i == -7);
    CHECK(json::write(v) == R"({"a":[1,2.5,"x",true,null],"b":{"c":-7}})");

    CHECK_FALSE(json::parse(R"({"a":1,"a":2})", v, err)); // duplicate key
    CHECK(err.find("duplicate") != std::string::npos);
    CHECK_FALSE(json::parse(R"({"a":1} trailing)", v, err));
    CHECK_FALSE(json::parse(R"({"a":)", v, err));
    CHECK_FALSE(json::parse(R"([1,])", v, err));
    CHECK_FALSE(json::parse("", v, err));
    CHECK_FALSE(json::parse(R"(NaN)", v, err));
    CHECK_FALSE(json::parse(R"([1e999])", v, err)); // not finite

    std::string deep(json::kMaxDepth + 2, '[');
    deep += std::string(json::kMaxDepth + 2, ']');
    CHECK_FALSE(json::parse(deep, v, err));
    CHECK(err.find("depth") != std::string::npos);

    CHECK_FALSE(json::parse(std::string(json::kMaxBytes + 1, ' '), v, err));
}

// ---- Delivery order, ownership and limits -------------------------------------------------------

TEST_CASE("shuffled delivery gives the same history and the same world")
{
    const std::vector<Event> base = script();
    uint64_t referenceHash = 0;
    std::vector<Event> referenceHistory;
    for (uint64_t seed = 0; seed < 4; ++seed)
    {
        std::vector<Event> ev = base;
        if (seed != 0)
            shuffle(ev, seed);
        auto s = fresh();
        submitAll(*s, ev);
        REQUIRE(s->advance(320));
        if (seed == 0)
        {
            referenceHash = s->hashes().state;
            referenceHistory = s->history();
        }
        else
        {
            INFO("seed ", seed);
            CHECK(s->hashes().state == referenceHash);
            CHECK(sameHistory(s->history(), referenceHistory));
        }
    }
    // Shuffling must not be a no-op test: a different script gives a different world.
    std::vector<Event> other = base;
    other.erase(std::remove_if(other.begin(), other.end(), [](const Event& e) { return e.kind == EventKind::Shake; }),
                other.end());
    auto s = fresh();
    submitAll(*s, other);
    REQUIRE(s->advance(320));
    CHECK(s->hashes().state != referenceHash);
}

TEST_CASE("only the highest sequence move counts in a tick")
{
    auto a = fresh();
    auto b = fresh();
    REQUIRE(a->submit(spawn(1, 0, 0, 1.0f, 0.05f, 2.4f)));
    REQUIRE(b->submit(spawn(1, 0, 0, 1.0f, 0.05f, 2.4f)));
    // a: a stale move then the real one, in both orders; b: only the real one.
    REQUIRE(a->submit(move(1, 2, 5, 0.0f, -1.0f)));
    REQUIRE(a->submit(move(1, 1, 5, 1.0f, 0.0f)));
    REQUIRE(b->submit(move(1, 2, 5, 0.0f, -1.0f)));
    REQUIRE(a->advance(20));
    REQUIRE(b->advance(20));
    CHECK(a->hashes().state == b->hashes().state);
}

TEST_CASE("ownership: events are refused for the wrong seat or actor")
{
    auto s = fresh();
    REQUIRE(s->addSeat() == 2);
    REQUIRE(s->submit(spawn(1, 0, 0, 1.0f, 0.05f, 2.4f)));
    REQUIRE(s->submit(spawn(2, 0, 0, 2.5f, 0.05f, 1.0f)));
    REQUIRE(s->step());
    const SimObjectId p1 = s->seatActor(1);
    const SimObjectId p2 = s->seatActor(2);
    REQUIRE(p1 != SIM_NO_OBJECT);
    REQUIRE(p2 != SIM_NO_OBJECT);
    REQUIRE(p1 != p2);

    Event e = move(1, 10, 1, 1.0f, 0.0f);
    e.actor = p2; // seat 1 driving seat 2's character
    CHECK(s->submit(e).status == Status::WrongActor);
    e.actor = p1;
    CHECK(s->submit(e).status == Status::Ok);

    CHECK(s->submit(move(3, 11, 1, 1.0f, 0.0f)).status == Status::UnknownSeat);
    CHECK(s->submit(move(0, 12, 1, 1.0f, 0.0f)).status == Status::WrongActor); // the world has no body to move
    CHECK(s->submit(spawn(1, 13, 1, 0.0f, 0.0f, 0.0f)).status == Status::LimitExceeded); // one body per seat
    Event w = shake(1, 14, 1, 2.0f);
    w.actor = SIM_NO_OBJECT; // 0 means "my own character", still fine
    CHECK(s->submit(w).status == Status::Ok);
    w = shake(1, 15, 1, 2.0f);
    w.actor = 9999;
    CHECK(s->submit(w).status == Status::WrongActor);

    // A seat that never spawned cannot move or wipe.
    auto t = fresh();
    CHECK(t->submit(move(1, 0, 0, 1.0f, 0.0f)).status == Status::Ok); // order is free: judged by validate()
    CHECK(t->validate().status == Status::NoCharacter);
    CHECK(t->advance(1).status == Status::NoCharacter); // and a step refuses it
    auto t2 = fresh();
    CHECK(t2->submit(spawn(1, 1, 3, 1.0f, 0.05f, 1.0f)).status == Status::Ok);
    CHECK(t2->submit(move(1, 2, 2, 1.0f, 0.0f)).status == Status::Ok);
    CHECK(t2->validate().status == Status::NoCharacter); // the move is before the spawn tick
    auto t3 = fresh();
    CHECK(t3->submit(move(1, 3, 3, 1.0f, 0.0f)).status == Status::Ok); // delivered before its spawn
    CHECK(t3->submit(spawn(1, 1, 3, 1.0f, 0.05f, 1.0f)).status == Status::Ok);
    CHECK(t3->validate().status == Status::Ok);

    // Rejected events leave no trace in the history.
    CHECK(s->history().size() == 4); // 2 spawns, move, shake
}

TEST_CASE("bad arguments are refused and change nothing")
{
    auto s = fresh();
    REQUIRE(s->submit(spawn(1, 0, 0, 1.0f, 0.05f, 2.4f)));
    const size_t before = s->history().size();
    CHECK(s->submit(move(1, 1, 0, std::nanf(""), 0.0f)).status == Status::BadArgument);
    CHECK(s->submit(move(1, 2, 0, 0.0f, INFINITY)).status == Status::BadArgument);
    CHECK(s->submit(move(1, 3, 0, 0.0f, 0.0f, 0x80u)).status == Status::BadArgument);
    CHECK(s->submit(shake(1, 4, 0, -1.0f)).status == Status::BadArgument);
    CHECK(s->submit(shake(1, 5, 0, SIM_SHAKE_MAX_STRENGTH + 1.0f)).status == Status::BadArgument);
    CHECK(s->submit(shake(1, 6, 0, std::nanf(""))).status == Status::BadArgument);
    CHECK(s->submit(spawn(2, 7, 0, std::nanf(""), 0.0f, 0.0f)).status == Status::UnknownSeat);
    CHECK(s->submit(move(1, 8, kMaxTick + 1, 0.0f, 0.0f)).status == Status::TickTooFar);
    Event bad = move(1, 9, 0, 0.0f, 0.0f);
    bad.kind = static_cast<EventKind>(77);
    CHECK(s->submit(bad).status == Status::BadArgument);
    CHECK(s->history().size() == before);

    REQUIRE(s->step());
    CHECK(s->submit(move(1, 20, 0, 0.0f, 0.0f)).status == Status::TickInPast);
}

TEST_CASE("duplicate and aggregate limits")
{
    auto s = fresh();
    REQUIRE(s->submit(spawn(1, 0, 0, 1.0f, 0.05f, 2.4f)));

    // Same (seat, seq) twice is a duplicate, even across ticks and kinds.
    REQUIRE(s->submit(move(1, 1, 0, 1.0f, 0.0f)));
    CHECK(s->submit(move(1, 1, 0, 0.0f, 1.0f)).status == Status::DuplicateSeq);
    CHECK(s->submit(shake(1, 1, 7, 1.0f)).status == Status::DuplicateSeq);

    // Moves overwrite, so a tick takes at most kMaxMovesPerTick of them.
    for (uint32_t i = 0; i < kMaxMovesPerTick; ++i)
        REQUIRE(s->submit(move(1, 100 + i, 3, 1.0f, 0.0f)));
    CHECK(s->submit(move(1, 100 + kMaxMovesPerTick, 3, 1.0f, 0.0f)).status == Status::LimitExceeded);

    // Shakes add, so a tick takes at most kMaxShakesPerTick and their strengths may not sum past the maximum.
    REQUIRE(s->submit(shake(1, 200, 4, 12.0f)));
    CHECK(s->submit(shake(1, 201, 4, 9.0f)).status == Status::LimitExceeded); // 21 > 20
    REQUIRE(s->submit(shake(1, 202, 4, 8.0f)));                                // 20 is allowed
    CHECK(s->submit(shake(1, 203, 4, 0.5f)).status == Status::LimitExceeded);  // third shake
    REQUIRE(s->submit(shake(1, 204, 5, 8.0f)));                                // another tick is fine
    // The world seat has its own allowance.
    REQUIRE(s->submit(shake(0, 1, 4, 8.0f)));

    // Wipes: one per seat per tick.
    Event w;
    w.kind = EventKind::Wipe;
    w.seat = 1;
    w.seq = 300;
    w.tick = 6;
    REQUIRE(s->submit(w));
    w.seq = 301;
    CHECK(s->submit(w).status == Status::LimitExceeded);

    // Session cap.
    auto big = fresh();
    REQUIRE(big->submit(spawn(1, 0, 0, 1.0f, 0.05f, 2.4f)));
    size_t accepted = 1;
    for (uint32_t i = 1; accepted < kMaxEvents; ++i)
    {
        const Result r = big->submit(move(1, i, 1 + i / kMaxMovesPerTick, 1.0f, 0.0f));
        REQUIRE_MESSAGE(r, r.message);
        ++accepted;
    }
    CHECK(big->submit(move(1, 999999, 1000, 1.0f, 0.0f)).status == Status::LimitExceeded);
}

// ---- Checkpoints --------------------------------------------------------------------------------

TEST_CASE("restore into a fresh world mid-motion matches the original for 600 steps")
{
    const std::vector<Event> ev = script();
    auto original = fresh();
    submitAll(*original, ev);
    REQUIRE(original->advance(102)); // bodies have been moving since the shake at tick 100
    REQUIRE(original->tick() == 102);

    const Checkpoint cp = original->checkpoint();
    CHECK(cp.tick == 102);
    CHECK(cp.hashes.state == original->hashes().state);
    CHECK(!cp.hashes.systems.empty());

    // Through text, as a file would carry it.
    Checkpoint loaded;
    const Result parsed = Checkpoint::fromText(cp.toText(), loaded);
    REQUIRE_MESSAGE(parsed, parsed.message);

    Result r;
    auto restored = Session::restore(loaded, "", false, {}, r);
    REQUIRE_MESSAGE(r, r.message);
    REQUIRE(restored);
    CHECK(restored->tick() == 102);
    CHECK(firstDifference(original->hashes(), restored->hashes()).empty());
    CHECK(restored->world() != original->world());

    for (int i = 0; i < 600; ++i)
    {
        REQUIRE(original->step());
        REQUIRE(restored->step());
        const std::string diff = firstDifference(original->hashes(), restored->hashes());
        INFO("tick ", original->tick());
        REQUIRE_MESSAGE(diff.empty(), "first differing hash: ", diff);
    }
    CHECK(original->tick() == 702);
}

TEST_CASE("a checkpoint carries pending inputs")
{
    auto original = fresh();
    submitAll(*original, script());
    REQUIRE(original->advance(99)); // the shake for tick 100 is still pending, as are moves
    const Checkpoint cp = original->checkpoint();

    Result r;
    auto restored = Session::restore(cp, "", false, {}, r);
    REQUIRE_MESSAGE(r, r.message);
    REQUIRE(original->advance(50));
    REQUIRE(restored->advance(50));
    CHECK(firstDifference(original->hashes(), restored->hashes()).empty());
}

TEST_CASE("checkpoint taken before any step restores too")
{
    auto original = fresh();
    submitAll(*original, script());
    Result r;
    auto restored = Session::restore(original->checkpoint(), "", false, {}, r);
    REQUIRE_MESSAGE(r, r.message);
    REQUIRE(original->advance(30));
    REQUIRE(restored->advance(30));
    CHECK(firstDifference(original->hashes(), restored->hashes()).empty());
}

TEST_CASE("a restored world that disagrees with the record is refused and the difference named")
{
    auto original = fresh();
    submitAll(*original, script());
    REQUIRE(original->advance(110));

    Checkpoint cp = original->checkpoint();
    cp.hashes.state ^= 1u;
    Result r;
    auto restored = Session::restore(cp, "", false, {}, r);
    CHECK_FALSE(restored);
    CHECK(r.status == Status::Mismatch);
    CHECK(r.message.find("state") != std::string::npos);

    cp = original->checkpoint();
    REQUIRE_FALSE(cp.hashes.systems.empty());
    cp.hashes.systems[0].second ^= 1u;
    restored = Session::restore(cp, "", false, {}, r);
    CHECK_FALSE(restored);
    CHECK(r.status == Status::Mismatch);
    CHECK(r.message.find(cp.hashes.systems[0].first) != std::string::npos);

    // History that does not produce the recorded world (an event dropped) is caught the same way.
    cp = original->checkpoint();
    cp.events.erase(std::remove_if(cp.events.begin(), cp.events.end(),
                                   [](const Event& e) { return e.kind == EventKind::Shake && e.seat == 1; }),
                    cp.events.end());
    restored = Session::restore(cp, "", false, {}, r);
    CHECK_FALSE(restored);
    CHECK(r.status == Status::Mismatch);
}

TEST_CASE("incompatible checkpoints are refused with a clear message")
{
    auto original = fresh();
    submitAll(*original, script());
    REQUIRE(original->advance(10));
    const Checkpoint good = original->checkpoint();

    auto textWith = [&](const std::string& key, json::Value v) {
        json::Value root = good.toJson();
        for (auto& m : root.members)
            if (m.first == key)
                m.second = std::move(v);
        return json::write(root);
    };

    Checkpoint out;
    Result r = Checkpoint::fromText(textWith("version", json::Value::makeInt(kCheckpointVersion + 1)), out);
    CHECK(r.status == Status::IncompatibleVersion);
    CHECK(r.message.find("version") != std::string::npos);
    r = Checkpoint::fromText(textWith("version", json::Value::makeInt(0)), out);
    CHECK(r.status == Status::IncompatibleVersion);
    r = Checkpoint::fromText(textWith("rules", json::Value::makeString("headless-replay-0")), out);
    CHECK(r.status == Status::IncompatibleRules);
    CHECK(r.message.find("headless-replay-0") != std::string::npos);
    r = Checkpoint::fromText(textWith("format", json::Value::makeString("something-else")), out);
    CHECK(r.status == Status::BadCheckpoint);
    r = Checkpoint::fromText("not json", out);
    CHECK(r.status == Status::BadCheckpoint);
    r = Checkpoint::fromText(textWith("tick", json::Value::makeString("ten")), out);
    CHECK(r.status == Status::BadCheckpoint);
    r = Checkpoint::fromText(textWith("events", json::Value::makeInt(1)), out);
    CHECK(r.status == Status::BadCheckpoint);

    // A checkpoint for another scene is refused before any stepping.
    Checkpoint other = good;
    other.sceneDigest = "0123456789abcdef";
    Result rr;
    auto restored = Session::restore(other, "", false, {}, rr);
    CHECK_FALSE(restored);
    CHECK(rr.status == Status::SceneMismatch);

    // A checkpoint that names more events than the session allows, or a tick it cannot reach.
    Checkpoint far = good;
    far.tick = kMaxTick + 1;
    restored = Session::restore(far, "", false, {}, rr);
    CHECK_FALSE(restored);
    CHECK(rr.status == Status::BadCheckpoint);

    // The untouched one still restores.
    restored = Session::restore(good, "", false, {}, rr);
    CHECK_MESSAGE(restored, rr.message);
}

TEST_CASE("replay from history alone reproduces the run")
{
    auto original = fresh();
    submitAll(*original, script());
    REQUIRE(original->advance(320));
    Result r;
    auto again = Session::replay(original->history(), original->seatCount(), 320, "", false, {}, r);
    REQUIRE_MESSAGE(r, r.message);
    CHECK(firstDifference(original->hashes(), again->hashes()).empty());
}

TEST_CASE("per-system hashes isolate which system diverged")
{
    auto a = fresh();
    auto b = fresh();
    submitAll(*a, script());
    std::vector<Event> altered = script();
    altered.push_back(shake(0, 9999, 50, 1.0f)); // only rigid bodies and objects see this
    submitAll(*b, altered);
    REQUIRE(a->advance(60));
    REQUIRE(b->advance(60));
    CHECK(a->hashes().state != b->hashes().state);
    CHECK(firstDifference(a->hashes(), b->hashes()) != "");
    bool anyDiffers = false;
    for (size_t i = 0; i < a->hashes().systems.size(); ++i)
        if (a->hashes().systems[i].second != b->hashes().systems[i].second)
            anyDiffers = true;
    CHECK(anyDiffers);
}

// ---- Experiments --------------------------------------------------------------------------------

namespace
{
const char* kGoodExperiment = R"({
  "format": "sim-experiment/1",
  "id": "test.walk_shake",
  "claim": "A walking, shaking player gives a replayable world.",
  "steps": 120,
  "seats": [ { "name": "p1", "spawn": [1.0, 0.05, 2.4] } ],
  "events": [
    { "tick": 0, "seat": "p1", "type": "move", "move": [0, -1] },
    { "tick": 60, "seat": "p1", "type": "move", "move": [0, -1], "flags": ["jump"] },
    { "tick": 50, "seat": "world", "type": "shake", "strength": 4 }
  ],
  "assertions": [
    { "id": "feet-above-floor", "evidence": "observed", "at": 120, "kind": "character",
      "seat": "p1", "field": "feet_y", "op": "ge", "value": -0.01 },
    { "id": "replays", "evidence": "determinism", "kind": "replay_matches" },
    { "id": "restores", "evidence": "determinism", "kind": "restore_matches", "at": 55, "steps": 60 }
  ]
})";

Outcome run(const std::string& text) { return runExperiment(text, "", false); }

std::string replaceOnce(std::string text, const std::string& from, const std::string& to)
{
    const size_t at = text.find(from);
    REQUIRE(at != std::string::npos);
    text.replace(at, from.size(), to);
    return text;
}

const json::Value* assertionNamed(const Outcome& o, const std::string& id)
{
    const json::Value* list = o.report.find("assertions");
    if (!list)
        return nullptr;
    for (const json::Value& a : list->items)
        if (a.find("id") && a.find("id")->s == id)
            return &a;
    return nullptr;
}
} // namespace

TEST_CASE("experiment: a valid file passes and reports hashes and evidence")
{
    const Outcome o = run(kGoodExperiment);
    INFO(json::write(o.report));
    REQUIRE(o.verdict == Verdict::Pass);
    CHECK(o.report.find("verdict")->s == "pass");
    CHECK(o.report.find("steps")->i == 120);
    CHECK(o.report.find("hash")->s.size() == 16);
    REQUIRE(o.report.find("system_hashes") != nullptr);
    REQUIRE(assertionNamed(o, "replays") != nullptr);
    CHECK(assertionNamed(o, "replays")->find("status")->s == "pass");
    CHECK(assertionNamed(o, "feet-above-floor")->find("evidence")->s == "observed");
    const json::Value* classes = o.report.find("evidence");
    REQUIRE(classes != nullptr);
    CHECK(classes->find("determinism")->i == 2);
    CHECK(classes->find("observed")->i == 1);

    // Same file, same verdict, byte for byte.
    CHECK(json::write(run(kGoodExperiment).report) == json::write(o.report));
}

TEST_CASE("experiment: a false assertion fails the verdict with the observed value")
{
    const Outcome o = run(replaceOnce(kGoodExperiment, R"("op": "ge", "value": -0.01)", R"("op": "ge", "value": 50)"));
    REQUIRE(o.verdict == Verdict::Fail);
    const json::Value* a = assertionNamed(o, "feet-above-floor");
    REQUIRE(a != nullptr);
    CHECK(a->find("status")->s == "fail");
    CHECK(a->find("observed") != nullptr);
}

TEST_CASE("experiment: invalid files are rejected before anything runs")
{
    const std::vector<std::pair<std::string, std::string>> bad = {
        {"not json", "{"},
        {"wrong format", replaceOnce(kGoodExperiment, "sim-experiment/1", "sim-experiment/2")},
        {"missing id", replaceOnce(kGoodExperiment, R"("id": "test.walk_shake",)", "")},
        {"unknown top-level field", replaceOnce(kGoodExperiment, R"("steps": 120,)", R"("steps": 120, "extra": 1,)")},
        {"steps over ceiling", replaceOnce(kGoodExperiment, R"("steps": 120)", R"("steps": 100001)")},
        {"negative steps", replaceOnce(kGoodExperiment, R"("steps": 120)", R"("steps": -1)")},
        {"limit above ceiling",
         replaceOnce(kGoodExperiment, R"("steps": 120,)", R"("steps": 120, "limits": {"max_steps": 100001},)")},
        {"steps over own limit",
         replaceOnce(kGoodExperiment, R"("steps": 120,)", R"("steps": 120, "limits": {"max_steps": 100},)")},
        {"unknown seat", replaceOnce(kGoodExperiment, R"("seat": "p1", "type": "move", "move": [0, -1] })",
                                     R"("seat": "p9", "type": "move", "move": [0, -1] })")},
        {"unknown event type", replaceOnce(kGoodExperiment, R"("type": "shake")", R"("type": "explode")")},
        {"unknown flag", replaceOnce(kGoodExperiment, R"("flags": ["jump"])", R"("flags": ["fly"])")},
        {"tick after end", replaceOnce(kGoodExperiment, R"("tick": 50)", R"("tick": 121)")},
        {"unknown assertion kind", replaceOnce(kGoodExperiment, R"("kind": "replay_matches")", R"("kind": "vibes")")},
        {"unknown evidence class", replaceOnce(kGoodExperiment, R"("evidence": "observed")", R"("evidence": "hunch")")},
        {"evidence does not fit kind",
         replaceOnce(kGoodExperiment, R"("evidence": "determinism", "kind": "replay_matches")",
                     R"("evidence": "measured", "kind": "replay_matches")")},
        {"duplicate assertion id", replaceOnce(kGoodExperiment, R"("id": "replays")", R"("id": "feet-above-floor")")},
        {"restore past the end", replaceOnce(kGoodExperiment, R"("steps": 60 })", R"("steps": 100 })")},
        {"bad op", replaceOnce(kGoodExperiment, R"("op": "ge")", R"("op": "approximately")")},
        {"non-numeric value", replaceOnce(kGoodExperiment, R"("value": -0.01)", R"("value": "low")")},
        {"duplicate keys", replaceOnce(kGoodExperiment, R"("id": "test.walk_shake",)",
                                       R"("id": "test.walk_shake", "id": "again",)")},
        {"move with a seat that is the world",
         replaceOnce(kGoodExperiment, R"("seat": "world", "type": "shake")", R"("seat": "world", "type": "move")")},
        {"too many seats",
         replaceOnce(kGoodExperiment, R"("seats": [ { "name": "p1", "spawn": [1.0, 0.05, 2.4] } ],)",
                     R"("seats": [ {"name":"a","spawn":[1,0,1]},{"name":"b","spawn":[1,0,1]},{"name":"c","spawn":[1,0,1]},
                       {"name":"d","spawn":[1,0,1]},{"name":"e","spawn":[1,0,1]},{"name":"f","spawn":[1,0,1]},
                       {"name":"g","spawn":[1,0,1]},{"name":"h","spawn":[1,0,1]} ],)")},
    };
    for (const auto& [name, text] : bad)
    {
        INFO("case: ", name);
        const Outcome o = run(text);
        CHECK(o.verdict == Verdict::Invalid);
        CHECK(o.report.find("verdict")->s == "invalid");
        const json::Value* errors = o.report.find("errors");
        REQUIRE(errors != nullptr);
        CHECK_FALSE(errors->items.empty());
    }
}

TEST_CASE("experiment: event limits are enforced as invalid, not as a crash")
{
    // Five moves in one tick exceeds the per tick limit.
    std::string events;
    for (int i = 0; i < 5; ++i)
        events += R"({ "tick": 3, "seat": "p1", "type": "move", "move": [1, 0] },)";
    const Outcome o = run(replaceOnce(kGoodExperiment, R"("events": [)", R"("events": [)" + events));
    CHECK(o.verdict == Verdict::Invalid);
}

TEST_CASE("experiment: a question the world cannot answer is unsupported")
{
    const std::string text = replaceOnce(
        kGoodExperiment, R"({ "id": "replays")",
        R"({ "id": "mystery", "evidence": "measured", "at": 120, "kind": "measure", "key": "no_such_key", "op": "eq", "value": 0 },
    { "id": "replays")");
    const Outcome o = run(text);
    INFO(json::write(o.report));
    REQUIRE(o.verdict == Verdict::Unsupported);
    CHECK(assertionNamed(o, "mystery")->find("status")->s == "unsupported");
    CHECK(assertionNamed(o, "replays")->find("status")->s == "pass"); // the rest still ran
}

TEST_CASE("experiment: a failed assertion outranks an unsupported one")
{
    std::string text = replaceOnce(kGoodExperiment, R"("op": "ge", "value": -0.01)", R"("op": "ge", "value": 50)");
    text = replaceOnce(text, R"({ "id": "replays")",
                       R"({ "id": "mystery", "evidence": "measured", "at": 120, "kind": "measure", "key": "no_such_key", "op": "eq", "value": 0 },
    { "id": "replays")");
    CHECK(run(text).verdict == Verdict::Fail);
}

TEST_CASE("experiment: the total step budget bounds replays and restores")
{
    // 120 main steps + 120 replay steps + 60 restore steps = 300 > 200.
    const Outcome o =
        run(replaceOnce(kGoodExperiment, R"("steps": 120,)", R"("steps": 120, "limits": {"max_total_steps": 200},)"));
    CHECK(o.verdict == Verdict::Invalid);
}

TEST_CASE("experiment: observed pose and counts read through the public API")
{
    const std::string text = R"({
      "format": "sim-experiment/1", "id": "test.reads", "claim": "reads work", "steps": 30,
      "seats": [ { "name": "p1", "spawn": [1.0, 0.05, 2.4] } ],
      "events": [],
      "assertions": [
        { "id": "objects", "evidence": "observed", "at": 30, "kind": "object_count", "op": "ge", "value": 2 },
        { "id": "heat", "evidence": "observed", "at": 0, "kind": "heat_total", "op": "gt", "value": 0 },
        { "id": "pose", "evidence": "observed", "at": 30, "kind": "object_pose", "index": 0, "field": "y",
          "op": "within", "value": 0, "tolerance": 1000 },
        { "id": "grounded", "evidence": "observed", "at": 30, "kind": "character", "seat": "p1",
          "field": "grounded", "op": "eq", "value": 1 }
      ]
    })";
    const Outcome o = run(text);
    INFO(json::write(o.report));
    CHECK(o.verdict == Verdict::Pass);
}

TEST_CASE("experiment: scene digest mismatch is invalid")
{
    const Outcome o = run(replaceOnce(kGoodExperiment, R"("steps": 120,)",
                                      R"("steps": 120, "scene_digest": "0000000000000000",)"));
    CHECK(o.verdict == Verdict::Invalid);
}

TEST_CASE("experiment: a hob event needs a 1 or 0, a body and a world with a hob")
{
    const std::string withEvent = replaceOnce(kGoodExperiment, R"({ "tick": 50, "seat": "world", "type": "shake", "strength": 4 })",
                                              R"({ "tick": 1, "seat": "p1", "type": "hob", "on": 1 })");
    // The default room has no hob, so the library has nothing to switch: the run is an error, not a pass.
    const Outcome noHob = run(withEvent);
    INFO(json::write(noHob.report));
    CHECK(noHob.verdict == Verdict::Error);
    // A level other than 0 or 1, and a hob on the world seat, are refused before anything runs.
    CHECK(run(replaceOnce(withEvent, R"("on": 1)", R"("on": 2)")).verdict == Verdict::Invalid);
    CHECK(run(replaceOnce(withEvent, R"("seat": "p1", "type": "hob")", R"("seat": "world", "type": "hob")")).verdict == Verdict::Invalid);
    CHECK(run(replaceOnce(withEvent, R"("on": 1 })", R"("on": 1, "yaw": 0.0 })")).verdict == Verdict::Invalid);
}
