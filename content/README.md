# content

Everything the world is made of apart from code: scenes, building types, themes, props and materials. Hand-made and generated content use the same formats, so the loader never knows which it was given.

A second form, the single-file bundle with water behaviour, is described in [scenes/water_room/README.md](scenes/water_room/README.md); `sim_world_create_scene` builds a world from it.

The loader reads `scene.json`, `prop.json` and `material.json` (`sim/scene/`). `structures/` and `themes/` are formats for the generator, which does not exist yet. The README in each folder lists every field with its unit and valid range; change the README first when a format needs to change.

## Adding an object

1. A folder under `props/` with a `prop.json` (and, if it has a look, a `.glb` and a `SOURCE.md`).
2. A line in a scene's `place`.
3. A test that loads the scene and checks the object (see `tests/world/scene_tests.cpp`).

A new material is a folder under `materials/` with a `material.json` that gives its `source` and `licence`. No C++ changes in either case.

## Everything is data, and checked

Every value that can change the simulation is in the scene or its content, never a constant in a system. Each is validated when the scene loads: a value outside its documented range, a NaN, a missing field or a key the format does not have is an error that names the field. Nothing is clamped silently. The world hashes all of it.

```
content/
  scenes/<id>/scene.json      a place you can load: authored pieces, generate entries, or both
  structures/<id>.json        a building type: layout rules a generator turns into roles
  themes/<id>.json            what fills each role, plus changes to the generator's parameters
  props/<any folders>/<id>/   one object: prop.json, its mesh, its textures, SOURCE.md
  materials/<id>/             material.json, its textures, SOURCE.md
```

## Three choices, never nested

A scene combines a structure type, a theme and a seed:

```json
{ "id": "old_works", "generate": [{ "structure": "factory", "theme": "retro", "seed": 42 }] }
```

None of the three lives inside another. A retro factory and an industrial factory share the factory rules, and an industrial pipe belongs to no particular building. Nesting one choice under another (`themes/industrial/factory/`) copies everything the moment a second combination is wanted.

## Ids, not paths

Every `.json` file here has a top-level `"id"`: lowercase letters, digits and underscores, unique across all of `content/`. Every reference uses the id. Folders exist only for people browsing, so `props/` can be sorted into `props/doors/` today and reorganised later without breaking a reference. Use `"tags"` for searching and filtering. The guards check that every id is present, well formed and unique.

## Physical and visual halves

The simulation reads only the physical half of a prop or material: collision shape, mass, material values. Meshes and textures are for the host that draws them. A theme that swaps a wooden door for a steel one therefore changes collision, heat and damage as well as the look, and that is intended: the choice is data in the scene, so every machine makes the same one.

Hosts read files and hand the bytes to the simulation; `sim/` never opens a file.

## Binary files

- Meshes, textures and audio are stored with Git LFS (see `.gitattributes`). Install it from https://git-lfs.com before adding one; `cmake -P tools/bootstrap.cmake` configures it for the clone.
- Every folder that holds a binary file has a `SOURCE.md` saying who made it or where it came from, and its license. The repository is open source, so an asset without a license cannot be merged.

The guards reject a binary whose type is not in `.gitattributes`, and one with no `SOURCE.md` beside it.
