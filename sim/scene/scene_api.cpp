#include "scene/scene.hpp"
#include "sim/scene.h"

#include <new>
#include <string>
#include <string_view>
#include <vector>

namespace
{
void writeError(char* error, std::size_t size, const std::string& message)
{
    if (!error || size == 0)
        return;
    const std::size_t n = message.size() < size - 1 ? message.size() : size - 1;
    for (std::size_t i = 0; i < n; ++i)
        error[i] = message[i];
    error[n] = '\0';
}
} // namespace

extern "C" {

SimScene* sim_scene_load(const SimContentFile* files, size_t count, const char* scene_id, char* error,
                         size_t error_size)
{
    writeError(error, error_size, "");
    if (!scene_id || (count > 0 && !files))
    {
        writeError(error, error_size, "sim_scene_load needs a scene id and the content files");
        return nullptr;
    }
    try
    {
        std::vector<sim::scene::File> list;
        list.reserve(count);
        for (size_t i = 0; i < count; ++i)
        {
            if (!files[i].data && files[i].size > 0)
            {
                writeError(error, error_size, "content file " + std::to_string(i) + " has a size but no data");
                return nullptr;
            }
            list.push_back({files[i].kind, std::string_view(files[i].data ? files[i].data : "", files[i].size)});
        }
        auto* scene = new SimScene;
        std::string message;
        if (!sim::scene::load(list, scene_id, scene->scene, message))
        {
            delete scene;
            writeError(error, error_size, message);
            return nullptr;
        }
        return scene;
    }
    catch (const std::bad_alloc&)
    {
        writeError(error, error_size, "out of memory");
        return nullptr;
    }
}

void sim_scene_destroy(SimScene* scene)
{
    delete scene;
}

SimWorldDesc sim_scene_world_desc(const SimScene* scene)
{
    if (!scene)
        return SimWorldDesc{};
    SimWorldDesc d = scene->scene.worldDesc();
    d.scene = scene;
    return d;
}

uint64_t sim_scene_hash(const SimScene* scene)
{
    return scene ? scene->scene.hash() : 0;
}

int32_t sim_scene_object_count(const SimScene* scene)
{
    return scene ? static_cast<int32_t>(scene->scene.objectCount()) : 0;
}

} // extern "C"
