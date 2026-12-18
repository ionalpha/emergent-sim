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

/* Creates a world from one self-contained scene file: grid, heat, materials with their water
 * behaviour, props and the air (a bundle such as content/scenes/water_room/bundle.json). The
 * library never opens files: the host reads them. At most SIM_SCENE_MAX_BYTES bytes, UTF-8 JSON.
 * Returns NULL if the bytes are malformed, name a missing material, leave a range, exceed a
 * resource limit, or memory runs out. The same bytes give the same world on every machine. The
 * file-per-prop format of sim/scene.h is the other way to describe a room; both end in the same
 * world. */
#define SIM_SCENE_MAX_BYTES 65536
SimWorld* sim_world_create_scene(const char* bytes, size_t size);

/* Checks bundle bytes without creating a world. Returns 1 if valid. Otherwise returns 0 and, if
 * `error` is not NULL and error_size > 0, writes a NUL-terminated message that starts with the
 * field path (for example "props[3].material: unknown material \"wool\""). */
int sim_scene_validate(const char* bytes, size_t size, char* error, size_t error_size);

/* Independent in-memory snapshot including pending inputs. Advance either copy freely.
 * Returns NULL for a null source or restore failure. Destroy with sim_world_destroy. */
SimWorld* sim_world_clone(const SimWorld* source);

/* 1 while the world is healthy. 0 once a step found a fault (physics out of capacity, a failed
 * physics update, a value out of range). A fault stops the world. The failed step may have partially
 * applied. Inputs and character creation return 0 without changing a faulted world. Reads remain
 * available for diagnostics. Hosts must discard that frame and restore a healthy snapshot or start over.
 * Also 0 for a null world. */
int sim_world_ok(const SimWorld* world);

/* Why the world faulted, or an empty string while it is healthy. Valid until the next step. */
const char* sim_world_fault(const SimWorld* world);

void sim_world_destroy(SimWorld* world);

/* Advances one fixed step: every system in registry order, then clears the queued inputs. */
void sim_world_step(SimWorld* world);
uint64_t sim_world_step_count(const SimWorld* world);

/* FNV-1a hash over all simulation state, queued inputs included. Equal hashes mean the two
 * worlds will step identically. */
uint64_t sim_world_state_hash(const SimWorld* world);

/* Diagnostic hash of one system's private state. Returns 0 on null or unknown name.
 * Shared objects and pending inputs belong to the whole-world hash only. */
uint64_t sim_world_system_hash(const SimWorld* world, const char* name);

/* Registered name in step order, starting at 0. NULL at the end or for a null world.
 * The name is valid for the lifetime of the library. Persist the name instead of the index. */
const char* sim_world_system_name(const SimWorld* world, size_t index);

/* An exact integer measurement by key, or INT64_MIN if the key is unknown or the world is null.
 *   towel_mg      water held by every towel-like holder (material "wipes")
 *   air_mg        water vapour in the room air
 *   glass_mg      water held by every film holder (material "film", a pane)
 *   water_mg      air + every holder
 *   exported_mg   water that left through an open boundary
 *   energy_mj     sensible energy of air and props plus latent energy of vapour, in mJ
 *   exported_mj   latent energy carried out by exported vapour
 *   boundary_mj   signed energy from grid heating and fixed surfaces
 *   air_mc, temperature_mc:<id>   air or prop temperature in millidegrees Celsius
 *   evaporated_mg, condensed_mg, absorbed_mg, wiped_mg   last step's transfer amounts
 *   holder:<id>   water held by the scene prop with this id
 * Water is in milligrams. Measuring never changes the simulation. */
int64_t sim_world_measure(const SimWorld* world, const char* key);

/* ---- Objects: everything with a place and a shape, whichever system moves it ---------------- */

typedef uint32_t SimObjectId; /* 1 and up, never reused */
#define SIM_NO_OBJECT 0u

/* Queues an attempted wipe by `actor` (a character), applied by the next step. The attempt takes
 * water off wet panes within the configured wipe reach only if a towel is also in reach; the world cannot
 * know that when the call is made, so a return of 1 means the attempt was queued, not that water moved.
 * The last valid actor wins this step. Returns 0 for a null or faulted world, an unknown id, or an
 * object that is not a character. */
#define SIM_WIPE_REACH 2.0f
int sim_world_wipe(SimWorld* world, SimObjectId actor);

typedef enum SimObjectKind
{
    SIM_OBJECT_ROOM = 0,       /* the room shell: floor, ceiling and walls */
    SIM_OBJECT_CHARACTER = 5,  /* a character */
    SIM_OBJECT_PROP = 6,       /* anything placed from a prop file; what it is and does comes from its aspects */
    SIM_OBJECT_CURTAIN = 9,    /* a sheet pinned along the top edge */
    SIM_OBJECT_CHAIN_LINK = 8  /* one link of a hanging chain */
} SimObjectKind;

typedef enum SimShape
{
    SIM_SHAPE_BOX = 0,     /* extents: half extents x, y, z */
    SIM_SHAPE_CYLINDER = 3, /* local Y axis, extents: radius, half height, radius */
    SIM_SHAPE_SHEET = 2,   /* rest half extents, pose at the rail. See sim_world_curtain. */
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
