/* Simulation library C API: the world.
 *
 * Everything an engine, a test or a tool needs to drive the simulation goes through this header
 * and the system headers beside it (sim/heat.h, sim/rigid_bodies.h, sim/characters.h). The
 * library owns simulation state; callers send inputs and read results. Nothing here depends on
 * any engine: Godot is one host (hosts/godot), a plain console program is another
 * (hosts/headless).
 *
 * Every function accepts a null world and does nothing, returning zero or null.
 *
 * Units: heat is stored per cell as 16.16 fixed-point degrees Celsius (SIM_FIXED_ONE = 1 degree).
 * Positions are metres in a right-handed, Y-up frame. One step is 1/60 s.
 */
#ifndef SIM_SIM_H
#define SIM_SIM_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SIM_FIXED_ONE 65536
#define SIM_STEP_SECONDS (1.0f / 60.0f)
#define SIM_MAX_GRAVITY 1000.0f

typedef struct SimWorld SimWorld;
typedef struct SimScene SimScene; /* sim/scene.h */

/* What a world is created from: the grid and heat settings, and the scene that supplies the
 * objects. Fill it with sim_scene_world_desc (sim/scene.h) and edit the copy to try a variation;
 * the systems read the numeric fields, so those are what a variation changes. */
typedef struct SimWorldDesc
{
    int32_t cells_x;       /* grid size per axis, 1..512 */
    int32_t cells_y;
    int32_t cells_z;
    float cell_size;       /* metres per cell edge, > 0 */
    int32_t ambient_heat;  /* starting heat of every cell (16.16) */
    int32_t conductivity;  /* heat kernel k, 0..SIM_HEAT_MAX_CONDUCTIVITY */
    int32_t divisor;       /* heat kernel d; must satisfy 6 * k < d */
    int32_t source_x;      /* radiator cell, inside the grid; all three -1 for none */
    int32_t source_y;
    int32_t source_z;
    int32_t source_amount; /* heat added to the radiator cell per step (16.16) */
    float gravity[3];      /* m/s^2, each finite and at most SIM_MAX_GRAVITY in size; Y is up */
    const SimScene* scene; /* props to place; NULL for a bare grid with no objects. Only read during create. */
} SimWorldDesc;

/* Returns NULL if the description is invalid (see the ranges above) or memory runs out. The world
 * copies what it needs from the scene, so the scene may be destroyed afterwards. */
SimWorld* sim_world_create(const SimWorldDesc* desc);
void sim_world_destroy(SimWorld* world);

/* Advances one fixed step: every system in registry order, then clears the queued inputs. */
void sim_world_step(SimWorld* world);
uint64_t sim_world_step_count(const SimWorld* world);

/* FNV-1a hash over all simulation state, queued inputs included. Equal hashes mean the two
 * worlds will step identically. */
uint64_t sim_world_state_hash(const SimWorld* world);

/* ---- Objects: everything with a place and a shape, whichever system moves it ---------------- */

typedef uint32_t SimObjectId; /* 1 and up, never reused */
#define SIM_NO_OBJECT 0u

typedef enum SimObjectKind
{
    SIM_OBJECT_ROOM = 0,
    SIM_OBJECT_RADIATOR = 1,
    SIM_OBJECT_TOWEL = 2,
    SIM_OBJECT_PHOTOGRAPH = 3,
    SIM_OBJECT_CRATE = 4,
    SIM_OBJECT_CHARACTER = 5,
    SIM_OBJECT_PROP = 6 /* any prop whose prop.json names no more specific kind */
} SimObjectKind;

typedef enum SimShape
{
    SIM_SHAPE_BOX = 0,     /* extents: half extents x, y, z */
    SIM_SHAPE_CAPSULE = 1  /* upright; extents: radius, half height of the cylinder part, 0 */
} SimShape;

typedef struct SimObjectInfo
{
    SimObjectId id;
    int32_t kind;  /* SimObjectKind */
    int32_t shape; /* SimShape */
    float extents[3];
    int32_t is_static;
} SimObjectInfo;

/* Objects are indexed 0..count-1 in the order they were added; an index stays valid for the life
 * of the world. Each returns 1 and fills the output for a valid index, or returns 0 and writes
 * nothing. */
int32_t sim_world_object_count(const SimWorld* world);
int32_t sim_world_object_info(const SimWorld* world, int32_t index, SimObjectInfo* out_info);
/* position: centre x, y, z. rotation: quaternion x, y, z, w. */
int32_t sim_world_object_pose(const SimWorld* world, int32_t index, float out_position[3], float out_rotation[4]);
/* The pose before the last step, same layout. A host that draws faster than 60 Hz blends from
 * this to sim_world_object_pose by how far it is into the next step, so motion looks smooth on
 * any refresh rate without the host running physics of its own. */
int32_t sim_world_object_previous_pose(const SimWorld* world, int32_t index, float out_position[3],
                                       float out_rotation[4]);
/* Index of the object with this id, or -1. */
int32_t sim_world_object_index(const SimWorld* world, SimObjectId id);
/* The id of the prop (prop.json) an object was placed from, so a host can find its mesh. An empty
 * string for the room shell and for objects no prop made (a character), NULL for a bad index. The
 * pointer stays valid for the life of the world. */
const char* sim_world_object_prop(const SimWorld* world, int32_t index);

/* ---- Queries: asking never changes the simulation ------------------------------------------- */

typedef struct SimRayHit
{
    SimObjectId object;
    float fraction; /* 0..1 along the ray */
    float position[3];
    float normal[3];
} SimRayHit;

/* First solid object on the segment origin -> origin + displacement, skipping `ignore`.
 * Returns 1 and fills `out_hit`, or 0 if nothing is hit or no system answers collision queries. */
int32_t sim_world_raycast(const SimWorld* world, const float origin[3], const float displacement[3],
                          SimObjectId ignore, SimRayHit* out_hit);

/* SPIR-V for a kernel, for hosts that run the GPU backend themselves. NULL if unknown. */
const uint8_t* sim_kernel_spirv(const char* name, size_t* out_size);

#ifdef __cplusplus
}
#endif

#endif
