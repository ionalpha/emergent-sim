# scenes

A scene is a place a session can load: the room, the museum. One folder per scene, holding `scene.json` and anything only that scene uses.

```json
{
  "id": "museum",
  "name": "The Museum",
  "place": [
    { "prop": "bench_oak", "at": [2.0, 0.0, 4.5], "yaw": 90 }
  ],
  "generate": [
    { "structure": "gallery_wing", "theme": "industrial", "seed": 7, "at": [0, 0, 20] }
  ],
  "exhibits": [
    { "id": "exhibit_heat", "scene": "exhibit_heat", "at": [10, 0, 0] }
  ]
}
```

- `place` lists authored props by id with a position (metres) and yaw (degrees).
- `generate` runs a generator with a structure type, a theme and a seed. Its output is the same kind of placement list.
- A scene may include other scenes by id (the museum's exhibits), so each exhibit can also be loaded and tested on its own.

The world hashes the scene description it was created from. Two machines with different content diverge at the first hash check, not silently later.

How a session runs (play, spectate, replay, benchmark) is a mode, not part of the scene.
