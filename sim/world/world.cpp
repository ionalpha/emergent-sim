#include "world/world.hpp"

#include "core/hash.hpp"

#include <cmath>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace
{
bool descValid(const SimWorldDesc& d)
{
    for (std::int32_t n : {d.cells_x, d.cells_y, d.cells_z})
        if (n <= 0 || n > sim::scene::kMaxCellsPerAxis)
            return false;
    for (float g : d.gravity)
        if (!std::isfinite(g) || g > SIM_MAX_GRAVITY || g < -SIM_MAX_GRAVITY)
            return false;
    return std::isfinite(d.cell_size) && d.cell_size > 0.0f &&
           static_cast<std::int64_t>(d.cells_x) * d.cells_y * d.cells_z <= sim::kMaxSceneCells;
}

// Every number the world was created from goes into the hash, so two peers created from
// different data differ from the first hash they compare.
void hashDesc(sim::Hasher& h, const SimWorldDesc& d)
{
    h.value(d.cells_x);
    h.value(d.cells_y);
    h.value(d.cells_z);
    h.value(d.cell_size);
    h.value(d.ambient_heat);
    h.value(d.conductivity);
    h.value(d.divisor);
    h.value(d.source_x);
    h.value(d.source_y);
    h.value(d.source_z);
    h.value(d.source_amount);
    for (float g : d.gravity)
        h.value(g);
}

const sim::Object* objectAt(const SimWorld* world, int32_t index)
{
    if (!world || index < 0 || static_cast<std::size_t>(index) >= world->state.objects.size())
        return nullptr;
    return &world->state.objects[static_cast<std::size_t>(index)];
}

bool finite3(const float v[3])
{
    return std::isfinite(v[0]) && std::isfinite(v[1]) && std::isfinite(v[2]);
}
} // namespace

namespace sim
{
SimWorld* createWorld(std::shared_ptr<const Scene> scene, std::shared_ptr<const scene::Scene> content)
{
    if (!scene)
        return nullptr;
    auto* world = new (std::nothrow) SimWorld;
    if (!world)
        return nullptr;
    world->state.desc = scene->desc;
    // The scene is only read here; the world keeps a hash of it and the prop ids, not the pointer.
    world->state.desc.scene = nullptr;
    world->sceneHash = content ? content->hash() : 0;
    world->state.scene = std::move(scene);
    world->state.content = std::move(content);
    const scene::Scene* placed = world->state.content.get();
    try
    {
        if (placed)
            for (const scene::Prop& p : placed->props)
                world->state.propIds.push_back(p.id);
        for (std::size_t i = 0; i < kSystemRegistryCount; ++i)
        {
            SystemContext context{world->state.desc, world->state, static_cast<SystemId>(i), placed};
            std::unique_ptr<System> s = kSystemRegistry[i].create(context);
            if (!s)
            {
                delete world;
                return nullptr;
            }
            world->systems.push_back(std::move(s));
        }
    }
    catch (const std::bad_alloc&)
    {
        delete world;
        return nullptr;
    }
    return world;
}
} // namespace sim

extern "C" {

SimWorld* sim_world_create(const SimWorldDesc* desc)
{
    if (!desc || !descValid(*desc))
        return nullptr;
    try
    {
        std::shared_ptr<const sim::scene::Scene> content;
        if (desc->scene)
            content = std::make_shared<const sim::scene::Scene>(desc->scene->scene);
        return sim::createWorld(std::make_shared<const sim::Scene>(sim::sceneFromContent(*desc, content.get())),
                                content);
    }
    catch (const std::bad_alloc&)
    {
        return nullptr;
    }
}

SimWorld* sim_world_create_scene(const char* bytes, size_t size)
{
    try
    {
        sim::Scene scene;
        std::string error;
        if (!sim::parseScene(bytes, size, scene, error))
            return nullptr;
        auto content = std::make_shared<const sim::scene::Scene>(sim::contentFromBundle(scene));
        return sim::createWorld(std::make_shared<const sim::Scene>(std::move(scene)), std::move(content));
    }
    catch (const std::bad_alloc&)
    {
        return nullptr;
    }
}

int sim_scene_validate(const char* bytes, size_t size, char* error, size_t error_size)
{
    std::string message;
    bool ok = false;
    try
    {
        sim::Scene scene;
        ok = sim::parseScene(bytes, size, scene, message);
    }
    catch (const std::bad_alloc&)
    {
        message = "scene: out of memory";
    }
    if (!ok && error && error_size > 0)
    {
        const std::size_t n = message.size() < error_size - 1 ? message.size() : error_size - 1;
        std::memcpy(error, message.data(), n);
        error[n] = '\0';
    }
    return ok ? 1 : 0;
}

int sim_world_ok(const SimWorld* world)
{
    return world && world->state.fault.empty() ? 1 : 0;
}

const char* sim_world_fault(const SimWorld* world)
{
    return world ? world->state.fault.c_str() : "";
}

int sim_world_wipe(SimWorld* world, SimObjectId actor)
{
    if (!world || !world->state.fault.empty())
        return 0;
    const sim::Object* o = world->state.objects.find(actor);
    if (!o || o->kind != SIM_OBJECT_CHARACTER)
        return 0;
    // Whether a towel and a wet pane are in reach is decided when the step applies the wipe.
    world->state.wipeActor = actor;
    return 1;
}

int64_t sim_world_measure(const SimWorld* world, const char* key)
{
    if (!world || !key)
        return INT64_MIN;
    for (const auto& s : world->systems)
    {
        const std::int64_t v = s->measure(key);
        if (v != INT64_MIN)
            return v;
    }
    return INT64_MIN;
}

SimWorld* sim_world_clone(const SimWorld* source)
{
    if (!source)
        return nullptr;
    try
    {
        std::unique_ptr<SimWorld, decltype(&sim_world_destroy)> copy(
            sim::createWorld(source->state.scene, source->state.content), sim_world_destroy);
        if (!copy)
            return nullptr;
        copy->state.steps = source->state.steps;
        copy->state.objects = source->state.objects;
        copy->state.air = source->state.air;
        copy->state.inputs = source->state.inputs;
        copy->state.pushes = source->state.pushes;
        copy->state.fault = source->state.fault;
        copy->state.wipeActor = source->state.wipeActor;
        copy->state.heaterOn = source->state.heaterOn;
        copy->state.drives = source->state.drives;
        copy->state.plugSeated = source->state.plugSeated;
        copy->state.powerSupply = source->state.powerSupply;
        for (std::size_t i = 0; i < copy->systems.size(); ++i)
            if (!copy->systems[i]->restoreFrom(*source->systems[i]))
                return nullptr;
        if (sim_world_state_hash(copy.get()) != sim_world_state_hash(source))
            return nullptr;
        return copy.release();
    }
    catch (const std::bad_alloc&)
    {
        return nullptr;
    }
}

void sim_world_destroy(SimWorld* world)
{
    if (!world)
        return;
    // Systems go in reverse order, so one that registered for queries is gone after its users.
    while (!world->systems.empty())
        world->systems.pop_back();
    delete world;
}

void sim_world_step(SimWorld* world)
{
    if (!world || !world->state.fault.empty())
        return;
    world->state.objects.rememberPoses();
    for (auto& s : world->systems)
    {
        s->step(world->state);
        if (!world->state.fault.empty())
            return; // a faulted world stops here; nothing past this point looks like a good step
    }
    world->state.inputs.clear();
    world->state.pushes.clear();
    world->state.contactHeat.clear();
    world->state.wipeActor = SIM_NO_OBJECT;
    ++world->state.steps;
}

uint64_t sim_world_step_count(const SimWorld* world)
{
    return world ? world->state.steps : 0;
}

const char* sim_world_system_name(const SimWorld* world, size_t index)
{
    return world && index < world->systems.size() ? sim::kSystemRegistry[index].name : nullptr;
}

uint64_t sim_world_system_hash(const SimWorld* world, const char* name)
{
    if (!world || !name)
        return 0;
    for (std::size_t i = 0; i < world->systems.size(); ++i)
    {
        if (std::strcmp(name, sim::kSystemRegistry[i].name) == 0)
        {
            sim::Hasher h;
            world->systems[i]->hashState(h);
            return h.result();
        }
    }
    return 0;
}

uint64_t sim_world_state_hash(const SimWorld* world)
{
    if (!world)
        return 0;
    sim::Hasher h;
    h.value(world->state.steps);
    hashDesc(h, world->state.desc);
    h.value(world->sceneHash);
    h.value(world->state.scene ? world->state.scene->digest : std::uint64_t{0});
    h.value(world->state.wipeActor);
    h.bytes(world->state.fault.data(), world->state.fault.size());
    h.value(static_cast<std::uint64_t>(world->state.fault.size()));
    world->state.objects.hashState(h);
    world->state.inputs.hashState(h);
    world->state.pushes.hashState(h);
    for (const auto& s : world->systems)
        s->hashState(h);
    return h.result();
}

int32_t sim_world_object_count(const SimWorld* world)
{
    return world ? static_cast<int32_t>(world->state.objects.size()) : 0;
}

int32_t sim_world_object_info(const SimWorld* world, int32_t index, SimObjectInfo* out_info)
{
    const sim::Object* o = objectAt(world, index);
    if (!o || !out_info)
        return 0;
    SimObjectInfo info{};
    info.id = o->id;
    info.kind = o->kind;
    info.shape = o->shape;
    info.extents[0] = o->extents.x;
    info.extents[1] = o->extents.y;
    info.extents[2] = o->extents.z;
    info.is_static = o->isStatic ? 1 : 0;
    *out_info = info;
    return 1;
}

const char* sim_world_object_prop(const SimWorld* world, int32_t index)
{
    const sim::Object* o = objectAt(world, index);
    if (!o)
        return nullptr;
    if (o->prop == 0 || o->prop > world->state.propIds.size())
        return "";
    return world->state.propIds[o->prop - 1].c_str();
}

int32_t sim_world_object_pose(const SimWorld* world, int32_t index, float out_position[3], float out_rotation[4])
{
    const sim::Object* o = objectAt(world, index);
    if (!o || !out_position || !out_rotation)
        return 0;
    out_position[0] = o->position.x;
    out_position[1] = o->position.y;
    out_position[2] = o->position.z;
    out_rotation[0] = o->rotation.x;
    out_rotation[1] = o->rotation.y;
    out_rotation[2] = o->rotation.z;
    out_rotation[3] = o->rotation.w;
    return 1;
}

int32_t sim_world_object_previous_pose(const SimWorld* world, int32_t index, float out_position[3],
                                       float out_rotation[4])
{
    const sim::Object* o = objectAt(world, index);
    if (!o || !out_position || !out_rotation)
        return 0;
    out_position[0] = o->previousPosition.x;
    out_position[1] = o->previousPosition.y;
    out_position[2] = o->previousPosition.z;
    out_rotation[0] = o->previousRotation.x;
    out_rotation[1] = o->previousRotation.y;
    out_rotation[2] = o->previousRotation.z;
    out_rotation[3] = o->previousRotation.w;
    return 1;
}

int32_t sim_world_object_index(const SimWorld* world, SimObjectId id)
{
    return world ? world->state.objects.indexOf(id) : -1;
}

int32_t sim_world_raycast(const SimWorld* world, const float origin[3], const float displacement[3],
                          SimObjectId ignore, SimRayHit* out_hit)
{
    if (!world || !world->state.collision || !origin || !displacement || !out_hit)
        return 0;
    if (!finite3(origin) || !finite3(displacement))
        return 0;
    sim::QueryHit hit;
    if (!world->state.collision->raycast({origin[0], origin[1], origin[2]},
                                         {displacement[0], displacement[1], displacement[2]}, ignore, hit))
        return 0;
    out_hit->object = hit.object;
    out_hit->fraction = hit.fraction;
    out_hit->position[0] = hit.position.x;
    out_hit->position[1] = hit.position.y;
    out_hit->position[2] = hit.position.z;
    out_hit->normal[0] = hit.normal.x;
    out_hit->normal[1] = hit.normal.y;
    out_hit->normal[2] = hit.normal.z;
    return 1;
}

} // extern "C"
