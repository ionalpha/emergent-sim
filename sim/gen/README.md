# gen

Procedural generation that changes the simulation: structures, terrain, clutter. One folder per generator, each with a `README.md` and `tests/`.

A generator takes a structure type, a theme and a seed (all data from `content/`) and returns a scene description: the same placements a hand-made scene lists. The loader cannot tell the two apart, and neither can the systems.

Rules:

- Deterministic. The same inputs give the same output on every machine, because co-op peers and replays generate independently. The same determinism guards apply as everywhere in `sim/`.
- A generator includes only `core/`, `scene/`, the public API and its own files. It never touches `world/` or a system, and never includes another generator.
- No file IO. Content arrives as data from the host.

Procedural effects that never change simulation state (shader noise, decals, particle variation) belong to the host and do not go here.

No generator exists yet. The first will be `structure/`.
