# props

One folder per object, holding everything about it: `prop.json`, its mesh, its textures and `SOURCE.md`. Moving or deleting a prop touches one folder.

Group props into subfolders however browsing is easiest (`doors/`, `furniture/`). The path means nothing to the loader; the id in `prop.json` is what everything refers to.

```json
{
  "id": "crate",
  "name": "Crate",
  "tags": ["furniture"],
  "kind": "crate",
  "material": "default_solid",
  "static": false,
  "continuous": true,
  "collision": [{ "box": { "half": [0.15, 0.15, 0.15] } }],
  "convex_radius": 0.01,
  "visual": { "mesh": "crate.glb" }
}
```

- **Physical half** (everything except `name`, `tags` and `visual`): read by the simulation. Collision is simple shapes, never the render mesh, so `sim/` never parses a mesh format. Mass is not a field: it is the box volume times the material's density.
- **Visual half** (`visual`): read only by the host. Paths here are relative to this folder.

Meshes are glTF binary (`.glb`). Store source files (`.blend`) beside them if they are worth keeping; both go through Git LFS and the folder needs a `SOURCE.md`.

Unknown keys are refused, not ignored. A value outside its range is refused with the field named, never clamped. Every number that reaches the simulation is part of the world's state hash.

## Fields

| Field | Unit | Valid range | Required |
|---|---|---|---|
| `id` | | lowercase letters, digits, underscores; starts with a letter; unique | yes |
| `kind` | | `radiator`, `towel`, `photograph`, `crate`, `lamp` or `prop`. A `lamp` is the prop a scene hangs from a chain (see `chains` in the scene format); it must not be static. Hosts use it to pick a look until they load the mesh; new props use `prop`. | yes |
| `material` | | the id of a material | yes |
| `static` | | `true` (never moves) or `false` | yes |
| `continuous` | | `true` asks for continuous collision detection (fast, small bodies). Only for `static: false`. | yes |
| `collision` | | exactly one entry `{ "box": { "half": [x, y, z] } }` for now | yes |
| `collision[0].box.half` | m, half extents on each axis | above 0 to 100 | yes |
| `convex_radius` | m, rounding of the box edges | 0 to 100, and no more than the smallest half extent | yes |
| `heat_source.degrees_per_step` | degrees Celsius added to the source cell each step | above 0 to 100 | no |
| `container` | see below | | no |
| `hob` | see below; static props only | | no |
| `name`, `tags`, `visual` | | a string, an array of strings, an object | no |

A scene may place at most one prop with a `heat_source`; the heat system takes a single source cell for now.

## hob

A prop a character switches on and off. While on, it warms every loose box resting on its top face. The hob system reads this block; the heat lands in the resting object's temperature.

```json
{ "hob": { "power_w": 1500.0, "max_c": 250.0, "reach_m": 1.5, "contact_m": 0.02 } }
```

| Field | Unit | Range | Required |
|---|---|---|---|
| `power_w` | W handed to each object resting on the hob while it is on | 0 to 100000 | yes |
| `max_c` | degrees Celsius; a resting object is never warmed past it | 0 to 1000 | yes |
| `reach_m` | m, farthest a character's centre may be from the hob's centre and still switch it | 0 to 100 | yes |
| `contact_m` | m, how far above or below the top face an object's bottom face may be and still count as resting | 0 to 1 | yes |

An unknown key, a value outside its range, or a hob that is not `"static": true` is refused with an error naming the field.

## container

A prop that holds liquid water: a glass, a jug, a kettle. Water in this world is always held by something, never a room-wide pool, so that breaking the glass or tipping the jug can spill it. This block only describes the vessel. No system reads it yet; it is validated and hashed so the moisture system can use it later without a format change.

```json
{
  "container": {
    "capacity_g": 1500.0,
    "contents_g": 1000.0,
    "opening": { "at": [0.0, 0.1, 0.0], "direction": [0.0, 1.0, 0.0] }
  }
}
```

| Field | Unit | Valid range | Required |
|---|---|---|---|
| `capacity_g` | grams of liquid water the vessel holds when full | above 0 to 1000000 | yes |
| `contents_g` | grams of liquid water in it when the world is created | 0 to 1000000, and no more than `capacity_g` (a larger value is refused) | yes |
| `opening.at` | m, in the prop's own frame (origin at the centre of the collision box, axes as the box) | each component within the box's half extent on that axis | yes |
| `opening.direction` | the way water leaves, in the prop's own frame; normalised when read | three numbers from -1000 to 1000, not all zero | yes |

The opening moves and turns with the prop. Water that leaves through it goes along `direction`.

## Not supported yet

Several collision shapes, offset shapes and convex hulls in one prop. The format will take them as more entries in `collision`.
