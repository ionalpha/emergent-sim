/* Simulation library C API: scenes.
 *
 * A scene is a place a world is created from: grid size, heat settings and the props placed in it.
 * It is written as JSON under content/ (scene.json, prop.json, material.json). The simulation
 * never opens a file: a host reads the files and hands over the bytes, then asks for the scene it
 * wants by id. See content/README.md for the formats.
 *
 * Every function accepts a null scene and does nothing, returning zero or null.
 */
#ifndef SIM_SCENE_H
#define SIM_SCENE_H

#include "sim/sim.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* SimScene is declared in sim/sim.h, because SimWorldDesc points at one. */

typedef enum SimContentKind
{
    SIM_CONTENT_SCENE = 0,    /* a scene.json */
    SIM_CONTENT_PROP = 1,     /* a prop.json */
    SIM_CONTENT_MATERIAL = 2  /* a material.json */
} SimContentKind;

/* One content file: its kind (the host knows it from the file name) and its UTF-8 bytes. The
 * simulation reads the bytes during sim_scene_load and keeps no pointer into them. */
typedef struct SimContentFile
{
    int32_t kind; /* SimContentKind */
    const char* data;
    size_t size;
} SimContentFile;

/* Builds the scene with id `scene_id` from `files`, which must hold that scene and every prop and
 * material it refers to (extra files are checked too, so a broken prop fails even if no scene uses
 * it). Returns NULL on failure and, if `error` is not NULL and `error_size` > 0, writes a
 * NUL-terminated message saying which file and field was wrong. Free with sim_scene_destroy. */
SimScene* sim_scene_load(const SimContentFile* files, size_t count, const char* scene_id, char* error,
                         size_t error_size);
void sim_scene_destroy(SimScene* scene);

/* The world settings the scene describes (grid, heat, heat source cell, gravity) with `scene` set
 * to it. sim_world_create reads the scene while it builds the world and keeps its own copy, so
 * the scene can be destroyed as soon as the world exists. Numbers edited in the returned copy
 * before sim_world_create replace the scene's and are validated and hashed like any other.
 * All zero for a null scene. */
SimWorldDesc sim_scene_world_desc(const SimScene* scene);

/* FNV-1a over the resolved scene (every number that reaches the simulation), not over the file
 * text. The world folds it into its state hash. */
uint64_t sim_scene_hash(const SimScene* scene);

/* Number of props the scene places, including the room shell. The ids and the order are the
 * object table order of a world created from it, before anything else is added. */
int32_t sim_scene_object_count(const SimScene* scene);

#ifdef __cplusplus
}
#endif

#endif
