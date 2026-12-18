// sim_headless: runs the simulation with no engine at all, then prints the state hash.
//
// It exists to prove that the simulation library stands on its own: it links only `sim`, and CI
// builds and runs it on every platform. It drives the world with a fixed script (walk, jump,
// shake). Recorded input files and the replay mode replace the script when they exist.
//
//   sim_headless [--steps N] [--content DIR] [--scene ID]
//   sim_headless --experiment FILE [--scene FILE | --content DIR --scene ID]
//                                 runs a declarative experiment (docs/experiments.md), prints a JSON
//                                 verdict on stdout. Exit 0 pass, 1 fail, 2 invalid, 3 unsupported, 4 error.
//                                 --scene is then a bundle file (content/scenes/water_room/bundle.json), or
//                                 with --content the id of a content scene (room).
//
// N defaults to 600 (ten seconds). The world is built from the scene ID (default "room") found
// under DIR (default: the content/ folder of the checkout this was built from). Reading the files
// is this host's job; the simulation library is only handed their bytes.

#include "experiment.hpp"
#include "replay.hpp"
#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/rigid_bodies.h"
#include "sim/scene.h"
#include "sim/sim.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#ifndef SIM_CONTENT_DIR
#define SIM_CONTENT_DIR "content"
#endif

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

struct Options
{
    long steps = 600;
    bool stepsGiven = false;
    std::string content = SIM_CONTENT_DIR;
    bool contentGiven = false;
    std::string scene = "room";
    bool sceneGiven = false;
    std::string experiment;
    bool hasExperiment = false;
};

bool parseArguments(int argc, char** argv, Options& options)
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc)
        {
            char* end = nullptr;
            options.steps = std::strtol(argv[++i], &end, 10);
            options.stepsGiven = true;
            if (!end || *end != '\0' || options.steps < 0 || options.steps > 10'000'000)
                return false;
        }
        else if (std::strcmp(argv[i], "--content") == 0 && i + 1 < argc)
        {
            options.content = argv[++i];
            options.contentGiven = true;
        }
        else if (std::strcmp(argv[i], "--scene") == 0 && i + 1 < argc)
        {
            options.scene = argv[++i];
            options.sceneGiven = true;
        }
        else if (std::strcmp(argv[i], "--experiment") == 0 && i + 1 < argc && !options.hasExperiment)
        {
            options.experiment = argv[++i];
            options.hasExperiment = true;
        }
        else
        {
            return false;
        }
    }
    if (options.hasExperiment && options.stepsGiven)
        return false; // an experiment owns its step count
    if (options.hasExperiment && options.contentGiven && !options.sceneGiven)
        return false; // a content directory needs the id of the scene in it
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

bool readContent(const std::string& root, std::vector<std::string>& texts, std::vector<SimContentFile>& files);

int runExperimentFile(const Options& a)
{
    std::string text;
    if (!readFile(a.experiment, headless::json::kMaxBytes, text))
        return printInvalid("cannot read the experiment file (missing, unreadable or over " +
                            std::to_string(headless::json::kMaxBytes) + " bytes): " + a.experiment);
    if (a.contentGiven)
    {
        // --content DIR --scene ID: the world is made from a content scene, the way a game host does.
        auto content = std::make_shared<headless::ContentScene>();
        std::vector<SimContentFile> files;
        if (!readContent(a.content, content->texts, files))
            return printInvalid("no content files under " + a.content);
        content->files = std::move(files);
        content->id = a.scene;
        headless::useContentScene(content);
        return printVerdict(headless::runExperiment(text, "", true));
    }
    std::string scene;
    if (a.sceneGiven && !readFile(a.scene, SIM_SCENE_MAX_BYTES, scene))
        return printInvalid("cannot read the scene file (missing, unreadable or over " +
                            std::to_string(SIM_SCENE_MAX_BYTES) + " bytes): " + a.scene);
    return printVerdict(headless::runExperiment(text, scene, a.sceneGiven));
}

// Every scene.json, prop.json and material.json under `root`, in path order.
bool readContent(const std::string& root, std::vector<std::string>& texts, std::vector<SimContentFile>& files)
{
    namespace fs = std::filesystem;
    std::error_code ec;
    std::vector<fs::path> paths;
    for (fs::recursive_directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec))
        if (it->is_regular_file(ec))
            paths.push_back(it->path());
    if (ec)
        return false;
    std::sort(paths.begin(), paths.end());
    std::vector<int32_t> kinds;
    for (const fs::path& path : paths)
    {
        const std::string name = path.filename().string();
        int32_t kind = -1;
        if (name == "scene.json")
            kind = SIM_CONTENT_SCENE;
        else if (name == "prop.json")
            kind = SIM_CONTENT_PROP;
        else if (name == "material.json")
            kind = SIM_CONTENT_MATERIAL;
        if (kind < 0)
            continue;
        std::ifstream in(path, std::ios::binary);
        texts.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        kinds.push_back(kind);
    }
    for (size_t i = 0; i < texts.size(); ++i)
        files.push_back({kinds[i], texts[i].data(), texts[i].size()});
    return !files.empty();
}
} // namespace

int main(int argc, char** argv)
{
    Options options;
    if (!parseArguments(argc, argv, options))
    {
        std::fprintf(stderr, "usage: sim_headless [--steps N] [--content DIR] [--scene ID]   (0 <= N <= 10000000)\n"
                             "       sim_headless --experiment FILE [--scene FILE]\n");
        return 2;
    }
    if (options.hasExperiment)
        return runExperimentFile(options);
    const long steps = options.steps;

    std::vector<std::string> texts;
    std::vector<SimContentFile> files;
    if (!readContent(options.content, texts, files))
    {
        std::fprintf(stderr, "sim_headless: no content files under %s\n", options.content.c_str());
        return 1;
    }
    char message[512] = {};
    SimScene* scene = sim_scene_load(files.data(), files.size(), options.scene.c_str(), message, sizeof message);
    if (!scene)
    {
        std::fprintf(stderr, "sim_headless: scene '%s': %s\n", options.scene.c_str(), message);
        return 1;
    }
    const SimWorldDesc desc = sim_scene_world_desc(scene);
    SimWorld* world = sim_world_create(&desc);
    sim_scene_destroy(scene);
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
