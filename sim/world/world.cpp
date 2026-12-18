#include "world/world.hpp"

#include "core/hash.hpp"

#include <cmath>
#include <cstring>
#include <new>

namespace
{
// Upper bound per axis. Keeps every cell index inside int32 with room to spare and bounds the
// allocation a bad description can request.
constexpr std::int32_t kMaxCellsPerAxis = 512;

bool gridValid(const SimWorldDesc& d)
{
    for (std::int32_t n : {d.cells_x, d.cells_y, d.cells_z})
        if (n <= 0 || n > kMaxCellsPerAxis)
            return false;
    return std::isfinite(d.cell_size) && d.cell_size > 0.0f;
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

extern "C" {

SimWorldDesc sim_default_room_desc(void)
{
    SimWorldDesc d{};
    d.cells_x = 16; // 4.0 m
    d.cells_y = 10; // 2.5 m
    d.cells_z = 12; // 3.0 m
    d.cell_size = 0.25f;
    d.ambient_heat = 16 * SIM_FIXED_ONE;
    d.conductivity = 1;
    d.divisor = 8;
    d.source_x = 3; // the radiator's cell, against the back wall
    d.source_y = 1;
    d.source_z = 0;
    d.source_amount = SIM_FIXED_ONE / 2;
    return d;
}

SimWorld* sim_world_create(const SimWorldDesc* desc)
{
    if (!desc || !gridValid(*desc))
        return nullptr;
    auto* world = new (std::nothrow) SimWorld;
    if (!world)
        return nullptr;
    world->state.desc = *desc;
    try
    {
        for (std::size_t i = 0; i < sim::kSystemRegistryCount; ++i)
        {
            sim::SystemContext context{*desc, world->state, static_cast<sim::SystemId>(i)};
            std::unique_ptr<sim::System> s = sim::kSystemRegistry[i].create(context);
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

SimWorld* sim_world_clone(const SimWorld* source)
{
    if (!source)
        return nullptr;
    try
    {
        std::unique_ptr<SimWorld, decltype(&sim_world_destroy)> copy(
            sim_world_create(&source->state.desc), sim_world_destroy);
        if (!copy)
            return nullptr;
        copy->state.steps = source->state.steps;
        copy->state.objects = source->state.objects;
        copy->state.inputs = source->state.inputs;
        copy->state.pushes = source->state.pushes;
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
    if (!world)
        return;
    world->state.objects.rememberPoses();
    for (auto& s : world->systems)
        s->step(world->state);
    world->state.inputs.clear();
    world->state.pushes.clear();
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
