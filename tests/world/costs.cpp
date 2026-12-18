// Cost guards for stepping and hashing a world. See docs/performance.md.
//
//   sim_costs work         counts, never times: heap allocations over 240 steps and per hash, and the
//                          state hash of each workload. Fails (exit 1) when a budget is passed.
//   sim_costs ratio        the heat step against a plain C++ loop doing the same arithmetic in the
//                          same process, best of several runs. Fails when the ratio passes a limit.
//   sim_costs report [N]   median step and hash times over N runs (default 7), for before/after
//                          comparisons. Prints, never fails.
//
// Every mode exits non-zero on any problem, so CTest needs no output pattern to decide.

#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/rigid_bodies.h"
#include "sim/scene.h"
#include "sim/sim.h"
#include "support/content.hpp"
#include "support/world.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <new>
#include <string>
#include <vector>

// ---- Allocation counting ----------------------------------------------------------------------
// Replaces global operator new for this program only. Counts calls and bytes while enabled. Jolt
// allocates through its own hooks and is not counted; what this sees is the library's own C++ heap
// use (strings, vectors, streams), which is where a hash or a step quietly starts copying state.

namespace
{
std::atomic<bool> g_counting{false};
std::atomic<std::uint64_t> g_allocs{0};
std::atomic<std::uint64_t> g_bytes{0};

void* counted(std::size_t size, std::size_t align)
{
    if (g_counting.load(std::memory_order_relaxed))
    {
        g_allocs.fetch_add(1, std::memory_order_relaxed);
        g_bytes.fetch_add(size, std::memory_order_relaxed);
    }
    if (size == 0)
        size = 1;
#ifdef _MSC_VER
    void* p = align > alignof(std::max_align_t) ? _aligned_malloc(size, align) : std::malloc(size);
#else
    void* p = nullptr;
    if (align > alignof(std::max_align_t))
    {
        if (posix_memalign(&p, align, size) != 0)
            p = nullptr;
    }
    else
    {
        p = std::malloc(size);
    }
#endif
    if (!p)
        throw std::bad_alloc();
    return p;
}

void release(void* p, std::size_t align)
{
#ifdef _MSC_VER
    if (align > alignof(std::max_align_t))
        _aligned_free(p);
    else
        std::free(p);
#else
    (void)align;
    std::free(p);
#endif
}
} // namespace

void* operator new(std::size_t size) { return counted(size, 0); }
void* operator new[](std::size_t size) { return counted(size, 0); }
void* operator new(std::size_t size, std::align_val_t a) { return counted(size, static_cast<std::size_t>(a)); }
void* operator new[](std::size_t size, std::align_val_t a) { return counted(size, static_cast<std::size_t>(a)); }
void operator delete(void* p) noexcept { release(p, 0); }
void operator delete[](void* p) noexcept { release(p, 0); }
void operator delete(void* p, std::size_t) noexcept { release(p, 0); }
void operator delete[](void* p, std::size_t) noexcept { release(p, 0); }
void operator delete(void* p, std::align_val_t a) noexcept { release(p, static_cast<std::size_t>(a)); }
void operator delete[](void* p, std::align_val_t a) noexcept { release(p, static_cast<std::size_t>(a)); }
void operator delete(void* p, std::size_t, std::align_val_t a) noexcept { release(p, static_cast<std::size_t>(a)); }
void operator delete[](void* p, std::size_t, std::align_val_t a) noexcept { release(p, static_cast<std::size_t>(a)); }

namespace
{
using Clock = std::chrono::steady_clock;

// ---- Workloads --------------------------------------------------------------------------------
// Each one builds a world and drives it with a fixed script, so two runs do identical work.

struct Workload
{
    const char* name;
    SimWorld* world = nullptr;
    SimObjectId actor = SIM_NO_OBJECT;
    bool wipes = false; // the water room: a wipe every 30 steps keeps the moisture system working
    std::int64_t wiped = 0; // largest wiped_mg the moisture system reported; proves a wipe took water
    std::size_t cells = 0;
    ~Workload() { sim_world_destroy(world); }
    Workload(const char* n) : name(n) {}
    Workload(const Workload&) = delete;
    Workload& operator=(const Workload&) = delete;
};

SimWorldDesc scaledBareRoom(int scale)
{
    SimWorldDesc d = simtest::bareRoomDesc();
    d.cells_x *= scale;
    d.cells_y *= scale;
    d.cells_z *= scale;
    d.cell_size /= static_cast<float>(scale);
    d.source_x *= scale;
    d.source_y *= scale;
    d.source_z *= scale;
    return d;
}

std::size_t cellCount(const SimWorld* w)
{
    std::size_t n = 0;
    return sim_world_heat_cells(w, &n) ? n : 0;
}

bool openBare(Workload& w, int scale)
{
    const SimWorldDesc d = scaledBareRoom(scale);
    w.world = sim_world_create(&d);
    w.cells = cellCount(w.world);
    return w.world && w.cells == static_cast<std::size_t>(d.cells_x) * d.cells_y * d.cells_z;
}

// The room every system test runs in: shipped content, a walking character.
bool openRoom(Workload& w)
{
    const SimWorldDesc d = simtest::roomDesc();
    w.world = sim_world_create(&d);
    if (!w.world)
        return false;
    const float feet[3] = {2.0f, 0.0f, 2.0f};
    w.actor = sim_world_add_character(w.world, feet);
    w.cells = cellCount(w.world);
    return w.actor != SIM_NO_OBJECT;
}

// The bundle with water behaviour: glass, towel, radiator, moisture. A character wipes it.
bool openWaterRoom(Workload& w)
{
    std::ifstream in(std::string(SIM_CONTENT_DIR) + "/scenes/water_room/bundle.json", std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.empty())
        return false;
    w.world = sim_world_create_scene(bytes.data(), bytes.size());
    if (!w.world)
        return false;
    const float feet[3] = {2.4f, 0.05f, 1.1f};
    w.actor = sim_world_add_character(w.world, feet);
    w.wipes = true;
    w.cells = cellCount(w.world);
    return w.actor != SIM_NO_OBJECT;
}

// One scripted step: input first (every change from outside is an input), then the step.
bool advance(Workload& w)
{
    const std::uint64_t step = sim_world_step_count(w.world);
    if (w.actor != SIM_NO_OBJECT)
    {
        SimCharacterInput in{};
        if (step % 240 < 120)
            in.move_z = -1.0f;
        else
            in.move_x = 1.0f;
        if (step % 90 == 60)
            in.flags |= SIM_MOVE_JUMP;
        if (!sim_world_input_character(w.world, w.actor, &in))
            return false;
        if (step == 200 && !sim_world_input_shake(w.world, w.actor, 6.0f))
            return false;
        if (w.wipes && step % 30 == 1 && !sim_world_wipe(w.world, w.actor))
            return false;
    }
    sim_world_step(w.world);
    if (w.wipes)
        w.wiped = std::max(w.wiped, sim_world_measure(w.world, "wiped_mg"));
    return sim_world_ok(w.world) == 1;
}

struct Spec
{
    const char* name;
    bool (*open)(Workload&);
};

bool openBare1(Workload& w) { return openBare(w, 1); }
bool openBare8(Workload& w) { return openBare(w, 2); } // twice the cells per axis: 8x the cells

const Spec kSpecs[] = {
    {"bare_1x", openBare1},
    {"bare_8x", openBare8},
    {"room", openRoom},
    {"water_room", openWaterRoom},
};

constexpr std::size_t kSpecCount = sizeof kSpecs / sizeof kSpecs[0];

constexpr int kWarmup = 30; // steps before counting, so one-time growth is not charged to a step
constexpr int kSteps = 240;

// ---- work mode --------------------------------------------------------------------------------

// Per workload ceilings on heap use. A steady step allocates nothing in this library (the room
// worlds see one small one-off in 240 steps); a hash allocates nothing, because it streams state
// into the hasher. The numbers are ceilings, not targets: lower is always fine.
struct Budget
{
    std::uint64_t stepAllocs; // over the kSteps counted steps, in total
    std::uint64_t hashAllocs; // per sim_world_state_hash call
    const char* hash;         // after kWarmup + kSteps scripted steps; moves only with a deliberate change
    const char* systems;      // every system's own hash at the same point, in step order
};

// Air derives its sources from
// scene data, step count and poses, so its private hash is the empty digest.
// The hashes pin the outputs: an optimisation that changes one has changed behaviour.
//
// The room and water_room world hashes moved when props became aspects: the radiator, towel,
// photograph, crate and lamp are all prop objects now (their object kind changed), and the scene
// digest now covers each prop's aspect blocks. Every system's own hash equals the value on the
// commit this change was made from (heat, characters, rigid_bodies, heater and moisture), which is
// the proof that behaviour is unchanged. The bare workloads carry no props and kept their world
// hashes.
//
// The room's hashes moved again when the window blind became bodies: a placed wooden rail and five
// slats hung on Jolt cords. heat and heater kept their hashes; rigid_bodies, characters and moisture
// see the new objects.
//
// They moved again when the desk fan became three bodies on motorised hinges (base, head, rotor):
// heat and heater kept their hashes; rigid_bodies, characters and moisture see the new objects.
//
// They moved again with the fan's power cord: rigid_bodies, characters and moisture see the wall
// socket, sixteen cord links and the plug, and the rotor's motor now waits for power.
// Particles contribute their own state. Existing system digests and allocation limits are unchanged.
const Budget kBudgets[] = {
    {0, 0, "910aa881afb42c6d",
     "heat=eb1f2f356f461827 characters=a8c7f832281a39c5 rigid_bodies=1415e0774da540dd "
     "power=cbf29ce484222325 heater=cbf29ce484222325 moisture=977185c9e2b09500 "
     "air=cbf29ce484222325 particles=ee85fafd354b0935"},
    {0, 0, "b287154bb7f029b6",
     "heat=5f15609a802159cc characters=a8c7f832281a39c5 rigid_bodies=1415e0774da540dd "
     "power=cbf29ce484222325 heater=cbf29ce484222325 moisture=6913d5d4c7876efc "
     "air=cbf29ce484222325 particles=ee85fafd354b0935"},
    // The shorter pendant removes five bodies and shifts the following object IDs.
    // The tap and floor film also contribute to the moisture snapshot.
    // The deeper hollow pan changes its pose, contacts and dust support.
    // The central lamp changes the chain pose and the contacts beneath it.
    // A round pan changes contacts and dust support. Equal base area preserves the moisture digest.
    {4, 0, "be20a9c93eb9b3f4",
     "heat=eb1f2f356f461827 characters=de3935286fda961f rigid_bodies=db7fc767bcc13d50 "
     "power=e82573b10ac9a7d4 heater=082f2207b4e88cc4 moisture=1ffc507a8c603b36 "
     "air=cbf29ce484222325 particles=9f6f22eacf8503b6"},
    {4, 0, "34df8dc2bccf3cf6",
     "heat=eb1f2f356f461827 characters=934ea3c2182c6e61 rigid_bodies=6b7db9101a21ff45 "
     "power=cbf29ce484222325 heater=cbf29ce484222325 moisture=2effe1226d883979 "
     "air=cbf29ce484222325 particles=ee85fafd354b0935"},
};

static_assert(sizeof kBudgets / sizeof kBudgets[0] == kSpecCount, "every workload needs a budget row");

int runWork()
{
    int failures = 0;
    for (std::size_t s = 0; s < kSpecCount; ++s)
    {
        Workload w(kSpecs[s].name);
        if (!kSpecs[s].open(w))
        {
            std::printf("FAIL %s: workload did not open\n", w.name);
            return 1;
        }
        for (int i = 0; i < kWarmup; ++i)
            if (!advance(w))
            {
                std::printf("FAIL %s: step %d faulted or an input was refused\n", w.name, i);
                return 1;
            }

        g_allocs = 0;
        g_bytes = 0;
        g_counting = true;
        bool ok = true;
        for (int i = 0; i < kSteps && ok; ++i)
            ok = advance(w);
        g_counting = false;
        if (!ok)
        {
            std::printf("FAIL %s: a counted step faulted or an input was refused\n", w.name);
            return 1;
        }
        const std::uint64_t stepAllocs = g_allocs, stepBytes = g_bytes;

        constexpr int kHashes = 20;
        g_allocs = 0;
        g_bytes = 0;
        g_counting = true;
        std::uint64_t hash = 0;
        for (int i = 0; i < kHashes; ++i)
            hash = sim_world_state_hash(w.world);
        g_counting = false;
        const std::uint64_t hashAllocs = g_allocs, hashBytes = g_bytes;

        char hex[32];
        std::snprintf(hex, sizeof hex, "%016" PRIx64, hash);
        std::printf("%-10s cells=%zu step_allocs=%" PRIu64 " step_alloc_bytes=%" PRIu64 " hash_allocs=%" PRIu64
                    " hash_alloc_bytes=%" PRIu64 " hash=%s\n",
                    w.name, w.cells, stepAllocs, stepBytes, hashAllocs, hashBytes, hex);

        // Each system's own hash, so a moved world hash can be traced to the system that moved it.
        std::string systems;
        for (std::size_t i = 0; const char* name = sim_world_system_name(w.world, i); ++i)
        {
            char part[64];
            std::snprintf(part, sizeof part, "%s%s=%016" PRIx64, i ? " " : "", name,
                          sim_world_system_hash(w.world, name));
            systems += part;
        }
        std::printf("%-10s systems: %s\n", w.name, systems.c_str());

        const Budget& b = kBudgets[s];
        if (w.wipes && w.wiped <= 0)
        {
            std::printf("FAIL %s: no wipe removed any water, so the moisture path went unexercised\n", w.name);
            ++failures;
        }
        if (stepAllocs > b.stepAllocs)
        {
            std::printf("FAIL %s: %" PRIu64 " heap allocations over %d steps, budget %" PRIu64 " in total\n", w.name,
                        stepAllocs, kSteps, b.stepAllocs);
            ++failures;
        }
        if (hashAllocs > b.hashAllocs * kHashes)
        {
            std::printf("FAIL %s: %" PRIu64 " heap allocations over %d hashes, budget %" PRIu64 " per hash\n", w.name,
                        hashAllocs, kHashes, b.hashAllocs);
            ++failures;
        }
        if (std::strcmp(hex, b.hash) != 0)
        {
            std::printf("FAIL %s: state hash %s, expected %s. Stepping or hashing changed behaviour.\n", w.name, hex,
                        b.hash);
            ++failures;
        }
        if (systems != b.systems)
        {
            std::printf("FAIL %s: system hashes %s, expected %s\n", w.name, systems.c_str(), b.systems);
            ++failures;
        }
    }
    return failures ? 1 : 0;
}

// ---- ratio mode -------------------------------------------------------------------------------

// The arithmetic of the heat kernel in plain C++: truncating integer flow to each in-grid
// neighbour, plus the source. Independent of sim/, so it is both the yardstick and a check.
void referenceStep(const std::vector<std::int32_t>& cur, std::vector<std::int32_t>& next, const SimWorldDesc& d)
{
    const int X = d.cells_x, Y = d.cells_y, Z = d.cells_z;
    const int k = d.conductivity, div = d.divisor;
    const int source = (d.source_z * Y + d.source_y) * X + d.source_x;
    for (int z = 0; z < Z; ++z)
        for (int y = 0; y < Y; ++y)
            for (int x = 0; x < X; ++x)
            {
                const int i = (z * Y + y) * X + x;
                const int self = cur[static_cast<std::size_t>(i)];
                int delta = 0;
                if (x + 1 < X) delta += ((cur[static_cast<std::size_t>(i + 1)] - self) * k) / div;
                if (x > 0) delta += ((cur[static_cast<std::size_t>(i - 1)] - self) * k) / div;
                if (y + 1 < Y) delta += ((cur[static_cast<std::size_t>(i + X)] - self) * k) / div;
                if (y > 0) delta += ((cur[static_cast<std::size_t>(i - X)] - self) * k) / div;
                if (z + 1 < Z) delta += ((cur[static_cast<std::size_t>(i + X * Y)] - self) * k) / div;
                if (z > 0) delta += ((cur[static_cast<std::size_t>(i - X * Y)] - self) * k) / div;
                next[static_cast<std::size_t>(i)] = self + delta + (i == source ? d.source_amount : 0);
            }
}

double secondsSince(Clock::time_point t) { return std::chrono::duration<double>(Clock::now() - t).count(); }

// Limit on (world step time) / (reference loop time) on the 8x room. A step does more than the
// reference (a range check, the mean, the other systems), so the ratio is above 1 by design. The
// kernel before it stopped building a vector per neighbour measured about 9; now about 3.
constexpr double kMaxRatio = 6.0;

int runRatio()
{
    // Unoptimised code distorts both sides differently, so a ratio from it says nothing.
    constexpr bool kOptimised =
#ifdef NDEBUG
        true;
#else
        false;
#endif
    if (!kOptimised)
    {
        std::puts("SKIP ratio: needs an optimised build (Release or RelWithDebInfo)");
        return 77;
    }
    const SimWorldDesc d = scaledBareRoom(2);
    constexpr int kRuns = 9;
    constexpr int kRunSteps = 60;
    double bestWorld = 1e9, bestRef = 1e9;
    std::vector<std::int32_t> ref, scratch;
    for (int run = 0; run < kRuns; ++run)
    {
        simtest::World w(d);
        if (!w.ptr)
        {
            std::puts("FAIL ratio: world did not open");
            return 1;
        }
        const auto t0 = Clock::now();
        for (int i = 0; i < kRunSteps; ++i)
            sim_world_step(w.ptr);
        bestWorld = std::min(bestWorld, secondsSince(t0));

        std::size_t n = 0;
        const std::int32_t* field = sim_world_heat_cells(w.ptr, &n);
        ref.assign(n, d.ambient_heat);
        scratch.assign(n, 0);
        const auto t1 = Clock::now();
        for (int i = 0; i < kRunSteps; ++i)
        {
            referenceStep(ref, scratch, d);
            ref.swap(scratch);
        }
        bestRef = std::min(bestRef, secondsSince(t1));
        if (!field || std::memcmp(field, ref.data(), n * sizeof(std::int32_t)) != 0)
        {
            std::puts("FAIL ratio: the world's heat field differs from the reference loop");
            return 1;
        }
    }
    const double ratio = bestWorld / bestRef;
    std::printf("ratio world_step/reference=%.2f limit=%.2f (best of %d runs of %d steps)\n", ratio, kMaxRatio, kRuns,
                kRunSteps);
    if (ratio > kMaxRatio)
    {
        std::puts("FAIL ratio: the heat step is far slower than the arithmetic it does");
        return 1;
    }
    return 0;
}

// ---- report mode ------------------------------------------------------------------------------

double median(std::vector<double> v)
{
    std::sort(v.begin(), v.end());
    return v[v.size() / 2];
}

// Count C++ allocations only around the step. Sample the sheet after the timer stops.
int curtainReport(const char* path, int count)
{
    simtest::Scene scene(simtest::readDirectory(path), "net");
    if (!scene.ptr)
    {
        std::fprintf(stderr, "%s\n", scene.error.c_str());
        return 1;
    }
    simtest::World w(sim_scene_world_desc(scene.ptr));
    if (!w.ptr)
        return 1;
    SimCurtain net{};
    if (sim_world_curtain(w.ptr, count, &net) || (count && !sim_world_curtain(w.ptr, count - 1, &net)))
        return 1;
    constexpr int samples = 600;
    for (int i = 0; i < 300; ++i)
        sim_world_step(w.ptr);
    double times[samples];
    int sleeping = 0;
    g_allocs = 0;
    for (double& duration : times)
    {
        g_counting = true;
        const auto t = Clock::now();
        sim_world_step(w.ptr);
        duration = secondsSince(t) * 1e6;
        g_counting = false;
        if (!sim_world_ok(w.ptr))
            return 1;
        for (int i = 0; i < count; ++i)
        {
            if (!sim_world_curtain(w.ptr, i, &net))
                return 1;
            sleeping += !net.awake;
        }
    }
    std::sort(times, times + samples);
    std::printf("step_us p50=%.2f p95=%.2f new=%" PRIu64 " asleep=%d/%d\n",
                times[samples / 2], times[samples * 95 / 100], g_allocs.load(), sleeping, samples * count);
    return 0;
}

int runReport(int repeats)
{
    for (const Spec& spec : kSpecs)
    {
        std::vector<double> stepUs, hashUs;
        std::uint64_t hash = 0;
        std::size_t cells = 0;
        for (int r = 0; r < repeats; ++r)
        {
            Workload w(spec.name);
            if (!spec.open(w))
            {
                std::printf("FAIL %s: workload did not open\n", spec.name);
                return 1;
            }
            cells = w.cells;
            for (int i = 0; i < kWarmup; ++i)
                if (!advance(w))
                    return 1;
            auto t = Clock::now();
            for (int i = 0; i < kSteps; ++i)
                if (!advance(w))
                    return 1;
            stepUs.push_back(secondsSince(t) * 1e6 / kSteps);
            constexpr int kHashes = 200;
            t = Clock::now();
            for (int i = 0; i < kHashes; ++i)
                hash = sim_world_state_hash(w.world);
            hashUs.push_back(secondsSince(t) * 1e6 / kHashes);
        }
        std::printf("%-10s cells=%zu step_us=%.1f hash_us=%.1f (median of %d) hash=%016" PRIx64 "\n", spec.name, cells,
                    median(stepUs), median(hashUs), repeats, hash);
    }
    return 0;
}
} // namespace

int main(int argc, char** argv)
{
    const std::string mode = argc > 1 ? argv[1] : "report";
    if (mode == "curtains" && argc == 4)
    {
        for (int n : {0, 1, 10})
            if (std::to_string(n) == argv[3])
                return curtainReport(argv[2], n);
        return 2;
    }
    if (mode == "work")
        return runWork();
    if (mode == "ratio")
        return runRatio();
    if (mode == "report")
    {
        const int repeats = argc > 2 ? std::atoi(argv[2]) : 7;
        return repeats >= 1 && repeats <= 1000 ? runReport(repeats) : 2;
    }
    std::fprintf(stderr, "usage: sim_costs work | ratio | report [repeats] | curtains CONTENT 0|1|10\n");
    return 2;
}
