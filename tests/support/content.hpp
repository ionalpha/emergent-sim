#pragma once

#include "sim/scene.h"
#include "sim/sim.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace simtest
{
// The bytes of every scene.json, prop.json and material.json under a directory, as the host
// hands them to sim_scene_load. The simulation never opens a file; this is the host's half.
struct Bundle
{
    std::vector<std::string> texts;
    std::vector<int32_t> kinds;

    void add(int32_t kind, std::string text)
    {
        kinds.push_back(kind);
        texts.push_back(std::move(text));
    }

    // Descriptors pointing into `texts`; valid until the next add().
    std::vector<SimContentFile> list() const
    {
        std::vector<SimContentFile> files;
        for (size_t i = 0; i < texts.size(); ++i)
            files.push_back({kinds[i], texts[i].data(), texts[i].size()});
        return files;
    }
};

inline Bundle readDirectory(const std::filesystem::path& root, const std::string& sceneFolder = {})
{
    std::vector<std::filesystem::path> paths;
    for (const auto& entry : std::filesystem::recursive_directory_iterator(root))
        if (entry.is_regular_file())
            paths.push_back(entry.path());
    std::sort(paths.begin(), paths.end());
    Bundle bundle;
    for (const auto& path : paths)
    {
        const std::string name = path.filename().string();
        int32_t kind = -1;
        if (name == "scene.json")
        {
            if (!sceneFolder.empty() && path.parent_path().filename() != sceneFolder)
                continue;
            kind = SIM_CONTENT_SCENE;
        }
        else if (name == "prop.json")
            kind = SIM_CONTENT_PROP;
        else if (name == "material.json")
            kind = SIM_CONTENT_MATERIAL;
        if (kind < 0)
            continue;
        std::ifstream in(path, std::ios::binary);
        bundle.add(kind, std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()));
    }
    return bundle;
}

// Owns a loaded scene for the length of a test.
struct Scene
{
    Scene(const Bundle& bundle, const char* id)
    {
        char message[512] = {};
        const auto list = bundle.list();
        ptr = sim_scene_load(list.data(), list.size(), id, message, sizeof message);
        error = message;
    }
    ~Scene() { sim_scene_destroy(ptr); }
    Scene(const Scene&) = delete;
    Scene& operator=(const Scene&) = delete;
    SimScene* ptr = nullptr;
    std::string error;
};

// The shipped content, read once. The room every system test runs in comes from here, so the
// tests exercise the same data a player gets.
inline Bundle& shippedContent()
{
    static Bundle bundle = readDirectory(SIM_CONTENT_DIR);
    return bundle;
}

// Tests that patch a room placement must not patch a matching placement in a different scene.
inline const Bundle& roomFixture()
{
    static const Bundle bundle = readDirectory(SIM_CONTENT_DIR, "room");
    return bundle;
}

inline const SimScene* shippedRoom()
{
    static Scene room(shippedContent(), "room");
    return room.ptr;
}

// Description of the shipped room. The returned desc points at a scene that lives for the whole
// run, so tests may copy it and edit numeric fields (a test of heat changes the source, say).
inline SimWorldDesc roomDesc()
{
    return sim_scene_world_desc(shippedRoom());
}

// The shipped room with the pan's water taken out, for tests of the hob that measure the metal
// alone. Lives for the whole run, like roomDesc().
inline SimWorldDesc dryRoomDesc()
{
    static Bundle bundle = [] {
        Bundle b = shippedContent();
        const std::string key = "\"contents_g\": 250.0";
        for (std::size_t i = 0; i < b.texts.size(); ++i)
        {
            const auto at = b.texts[i].find(key);
            if (b.kinds[i] == SIM_CONTENT_SCENE && at != std::string::npos)
                b.texts[i].replace(at, key.size(), "\"contents_g\": 0.0");
        }
        return b;
    }();
    static Scene room(bundle, "room");
    return sim_scene_world_desc(room.ptr);
}
} // namespace simtest
