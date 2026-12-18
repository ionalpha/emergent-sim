# props

One folder per object, holding everything about it: `prop.json`, its mesh, its textures and `SOURCE.md`. Moving or deleting a prop touches one folder.

Group props into subfolders however browsing is easiest (`doors/`, `furniture/`). The path means nothing to the loader; the id in `prop.json` is what everything refers to.

```json
{
  "id": "door_wood_panel",
  "tags": ["door", "retro"],
  "material": "oak",
  "mass": 28.0,
  "collision": [{ "box": { "half": [0.6, 1.05, 0.025], "at": [0, 1.05, 0] } }],
  "visual": { "mesh": "mesh.glb" }
}
```

- **Physical half** (`material`, `mass` in kg, `collision` in metres): read by the simulation. Collision is simple shapes or convex hulls, never the render mesh, so `sim/` never parses a mesh format.
- **Visual half** (`visual`): read only by the host. Paths here are relative to this folder.

Meshes are glTF binary (`.glb`). Store source files (`.blend`) beside them if they are worth keeping; both go through Git LFS.
