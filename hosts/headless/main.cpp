// sim_headless: runs the simulation with no engine at all, then prints the state hash.
//
// It exists to prove that the simulation library stands on its own: it links only `sim`, and CI
// builds and runs it on every platform. It drives the world with a fixed script (walk, jump,
// shake). Recorded input files and the replay mode replace the script when they exist.
//
//   sim_headless [--steps N]      N defaults to 600 (ten seconds)
//   sim_headless --experiment FILE [--scene FILE]
//                                 runs a declarative experiment (docs/experiments.md), prints a JSON
//                                 verdict on stdout. Exit 0 pass, 1 fail, 2 invalid, 3 unsupported, 4 error.

#include "experiment.hpp"
#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/rigid_bodies.h"
#include "sim/sim.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <string>

namespace
{
SimCharacterInput scriptedInput(uint64_t step)
{
    SimCharacterInput in{};
    if (step < 120)
        in.move_z = -1.0f; // walk towards the back wall
    else if (step < 240)
        in.move_x = 1.0f;
    if (step == 60 || step == 300)
        in.flags |= SIM_MOVE_JUMP;
    if (step >= 180 && step < 240)
        in.flags |= SIM_MOVE_SPRINT;
    return in;
}

struct Args
{
    long steps = 600;
    bool stepsGiven = false;
    std::string experiment;
    std::string scene;
    bool hasExperiment = false;
    bool hasScene = false;
};

bool parseArgs(int argc, char** argv, Args& a)
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc && !a.stepsGiven)
        {
            char* end = nullptr;
            a.steps = std::strtol(argv[++i], &end, 10);
            a.stepsGiven = true;
            if (!end || *end != '\0' || a.steps < 0 || a.steps > 10'000'000)
                return false;
        }
        else if (std::strcmp(argv[i], "--experiment") == 0 && i + 1 < argc && !a.hasExperiment)
        {
            a.experiment = argv[++i];
            a.hasExperiment = true;
        }
        else if (std::strcmp(argv[i], "--scene") == 0 && i + 1 < argc && !a.hasScene)
        {
            a.scene = argv[++i];
            a.hasScene = true;
        }
        else
        {
            return false;
        }
    }
    if (a.hasExperiment && a.stepsGiven)
        return false; // an experiment owns its step count
    if (a.hasScene && !a.hasExperiment)
        return false;
    return true;
}

// Reads a whole file. Refuses anything over `limit` bytes so a hostile path cannot exhaust memory.
bool readFile(const std::string& path, size_t limit, std::string& out)
{
#ifdef _MSC_VER
    std::FILE* f = nullptr;
    if (fopen_s(&f, path.c_str(), "rb") != 0)
        f = nullptr;
#else
    std::FILE* f = std::fopen(path.c_str(), "rb");
#endif
    if (!f)
        return false;
    out.clear();
    char buf[4096];
    bool ok = true;
    for (;;)
    {
        const size_t n = std::fread(buf, 1, sizeof buf, f);
        out.append(buf, n);
        if (out.size() > limit)
        {
            ok = false;
            break;
        }
        if (n < sizeof buf)
        {
            ok = std::ferror(f) == 0;
            break;
        }
    }
    std::fclose(f);
    return ok;
}

int printVerdict(const headless::Outcome& o)
{
    std::printf("%s\n", headless::json::write(o.report).c_str());
    return static_cast<int>(o.verdict);
}

int printInvalid(const std::string& why)
{
    using headless::json::Value;
    headless::Outcome o;
    o.verdict = headless::Verdict::Invalid;
    o.report = Value::makeObject();
    o.report.set("format", Value::makeString("sim-verdict/1"));
    o.report.set("verdict", Value::makeString("invalid"));
    Value errs = Value::makeArray();
    errs.push(Value::makeString(why));
    o.report.set("errors", std::move(errs));
    return printVerdict(o);
}

int runExperimentFile(const Args& a)
{
    std::string text;
    if (!readFile(a.experiment, headless::json::kMaxBytes, text))
        return printInvalid("cannot read the experiment file (missing, unreadable or over " +
                            std::to_string(headless::json::kMaxBytes) + " bytes): " + a.experiment);
    std::string scene;
    if (a.hasScene && !readFile(a.scene, SIM_SCENE_MAX_BYTES, scene))
        return printInvalid("cannot read the scene file (missing, unreadable or over " +
                            std::to_string(SIM_SCENE_MAX_BYTES) + " bytes): " + a.scene);
    return printVerdict(headless::runExperiment(text, scene, a.hasScene));
}
} // namespace

int main(int argc, char** argv)
{
    Args args;
    if (!parseArgs(argc, argv, args))
    {
        std::fprintf(stderr, "usage: sim_headless [--steps N]   (0 <= N <= 10000000)\n"
                             "       sim_headless --experiment FILE [--scene FILE]\n");
        return 2;
    }
    if (args.hasExperiment)
        return runExperimentFile(args);
    const long steps = args.steps;

    const SimWorldDesc desc = sim_default_room_desc();
    SimWorld* world = sim_world_create(&desc);
    if (!world)
    {
        std::fprintf(stderr, "sim_headless: sim_world_create failed\n");
        return 1;
    }

    const float feet[3] = {2.0f, 0.0f, 2.0f};
    const SimObjectId player = sim_world_add_character(world, feet);
    if (player == SIM_NO_OBJECT)
    {
        std::fprintf(stderr, "sim_headless: could not add the character\n");
        sim_world_destroy(world);
        return 1;
    }

    for (long i = 0; i < steps; ++i)
    {
        const uint64_t step = sim_world_step_count(world);
        const SimCharacterInput in = scriptedInput(step);
        if (!sim_world_input_character(world, player, &in) ||
            (step == 200 && !sim_world_input_shake(world, player, 6.0f)))
        {
            std::fprintf(stderr, "scripted input rejected at step %" PRIu64 "\n", step);
            sim_world_destroy(world);
            return 1;
        }
        sim_world_step(world);
        if (!sim_world_ok(world))
        {
            std::fprintf(stderr, "step %" PRIu64 " failed: %s\n", step, sim_world_fault(world));
            sim_world_destroy(world);
            return 1;
        }
    }

    SimCharacterState state{};
    sim_world_character_state(world, player, &state);
    std::printf("headless: steps %" PRIu64 ", objects %d, heat total %" PRId64 ", feet %.3f %.3f %.3f, hash %016" PRIx64 "\n",
                sim_world_step_count(world), sim_world_object_count(world), sim_world_heat_total(world),
                static_cast<double>(state.feet[0]), static_cast<double>(state.feet[1]),
                static_cast<double>(state.feet[2]), sim_world_state_hash(world));
    sim_world_destroy(world);
    return 0;
}
