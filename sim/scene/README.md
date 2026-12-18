# scene

The scene description: the in-memory form of `content/` that a world is created from, and the parser that builds it from bytes a host hands over.

- Hand-made scenes and generator output use this one type.
- `world/` and systems read it when a world is created; each system takes what it needs (heat reads the grid, rigid bodies read collision, shape and material values).
- It includes only `core/` and the public API, so generators can produce it without seeing the world.

The formats and every field's unit and range are in `content/README.md` and the README of each content folder. This file is about the code.

## Files

| File | What it holds |
|---|---|
| `json.hpp`, `json.cpp` | A small JSON reader. Strict: duplicate keys, bad escapes, control characters, numbers outside the JSON grammar and nesting deeper than 32 are errors. Errors carry a line and column. |
| `scene.hpp` | `Material`, `Prop`, `Container`, `Placement`, `Shell`, `Scene`, and `load()`. `SimScene` (the C handle) wraps a `Scene`. |
| `loader.cpp` | Turns the files into a `Scene`: reads each field with its range, refuses unknown keys, resolves ids, hashes the result. |
| `bundle.hpp`, `bundle.cpp` | The single-file bundle (`content/scenes/water_room/bundle.json`, format in its README): parsed into a `sim::Scene` that carries water, air and material behaviour. `sceneFromContent` builds the same type from a loaded content scene (props start dry); `contentFromBundle` builds a content scene from a bundle, so one body builder places the objects of both. The bundle parser keeps its own small JSON reader; unifying the two readers is open. |
| `scene_api.cpp` | The C functions in `sim/include/sim/scene.h`. |

## How loading works

1. The host passes every `scene.json`, `prop.json` and `material.json` it found as bytes. `sim/` never opens a file.
2. Every file is parsed and checked, whether or not the scene uses it, so a broken prop fails the load even if nobody placed it. Ids must be well formed and unique within their kind.
3. The scene is resolved: each placement names a prop by id, each prop names a material by id. The first use of a material or prop fixes its index, so adding an unused file changes nothing.
4. `Scene::hash()` folds every resolved number that reaches the simulation (not the file text) into one FNV-1a value. The world adds it to its state hash, so two machines with different content differ at the first hash check.

## Why a hand-rolled JSON reader

`AGENTS.md` asks for a reason before any dependency, and none of the existing ones parse JSON. The formats need objects, arrays, strings, booleans and numbers. A reader of about 400 lines that rejects everything ambiguous is easier to audit for determinism than a library whose number parsing and duplicate-key handling differ between versions. Numbers go through `std::from_chars`, which does not read the locale.

## Validation

Every numeric field has a documented range. A value outside it, a NaN, an infinity, a wrong type, a missing required key or a key the format does not have is an error naming the file's id and the field. Nothing is clamped and nothing is ignored.

## Not yet supported

`generate` and `exhibits` in `scene.json` (the generators and scene includes), compound or offset collision shapes (a prop has exactly one box), and any system reading a material's thermal or water values or a prop's container. These are carried, validated and hashed so that a later system can read them without a format change.
