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
| `heater` | see below; static props only | | no |
| `light` | see below; read by the host only | | no |
| `container` | see below | | no |
| `name`, `tags`, `visual` | | a string, an array of strings, an object | no |

## heater

A prop that gives off heat at a fixed power: a radiator, a hob, a stove. One block covers every kind. The old `heat_source` and `hob` blocks are gone; they are refused as unknown keys.

```json
{ "heater": { "power_w": 565.3125, "warms": "air" } }
```

```json
{
  "heater": {
    "power_w": 1500.0,
    "warms": "resting",
    "max_c": 250.0,
    "switch": { "reach_m": 1.5 },
    "contact_m": 0.02
  }
}
```

| Field | Unit | Range | Required |
|---|---|---|---|
| `power_w` | W given off while the heater is on | above 0 to 100000 | yes |
| `warms` | `"air"`: the heat goes into the heat grid cell the prop's centre is in (the scene may place at most one such prop, and it must be inside the grid). `"resting"`: the heat goes into each loose box resting on the top face, `power_w` to each. | `air` or `resting` | yes |
| `max_c` | degrees Celsius. For `air`, the source cell is never warmed past it. For `resting`, a resting object is never warmed past it. Absent: no limit. | -100 to 1000 | no |
| `switch` | a character may turn the heater on and off with `sim_world_input_heater`. A switched heater starts off. Absent: always on, and the input is refused. | an object | no |
| `switch.reach_m` | m, farthest a character's centre may be from the heater's centre and still switch it | above 0 to 100 | yes, if `switch` is given |
| `contact_m` | m, how far above or below the top face an object's bottom face may be and still count as resting | above 0 to 1 | yes for `resting`, refused for `air` |

For an `air` heater the loader converts watts to degrees per step for the scene's cell size: `power_w * 1000 / 60 / (cell_size^3 * 1206000)`, where 1206000 mJ per cubic metre per kelvin is the heat capacity of air. A result above 100 degrees per step is refused. A switch applied in one step reaches the air in the next.

An unknown key, a value outside its range, or a heater on a prop that is not `"static": true` is refused with an error naming the field (`prop <id>.heater.<field>`). The heater block is part of the world's state hash.

## light

A light the host draws at the prop. The simulation never reads it and the hash does not cover it, so the same scene with a different `light` block steps and hashes identically. A host that draws lights makes one per prop that has the block.

```json
{
  "light": {
    "colour": [1.0, 0.92, 0.82],
    "energy": 2.5,
    "range": 8.0,
    "offset": [0.0, -0.1, 0.0],
    "follows_temperature": false
  }
}
```

| Field | Unit | Range | Required |
|---|---|---|---|
| `colour` | red, green, blue | each 0 to 1 | yes |
| `energy` | host light energy (Godot's `light_energy`) | 0 to 100 | yes |
| `range` | m, distance at which the light fades out | above 0 to 1000 | yes |
| `offset` | m, from the prop's centre, in the prop's own frame | each from -1000 to 1000 | no (0, 0, 0) |
| `follows_temperature` | `true`: the host dims the light with the prop's temperature rather than keeping `energy` fixed | `true` or `false` | no (`false`) |

An unknown key or a value outside its range is refused with an error naming the field.

## container

A prop that holds liquid water: a glass, a jug, a kettle. Water in this world is always held by something, never a room-wide pool, so that breaking the glass or tipping the jug can spill it. The moisture system reads it: the water starts in the vessel, the opening is where vapour and spill leave, and a vessel on a hot surface warms its water and boils it at 100 C.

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
| `evaporation_mg_per_step` | mg, most the water loses to the room air per step below boiling | 0 to 1000000 | no, default 0 |
| `opening.at` | m, in the prop's own frame (origin at the centre of the collision box, axes as the box) | each component within the box's half extent on that axis | yes |
| `opening.direction` | the way water leaves, in the prop's own frame; normalised when read | three numbers from -1000 to 1000, not all zero | yes |

A scene may start one placement with its own amount: `{ "prop": "pan", "at": [...], "contents_g": 250.0 }`. The number replaces the prop's `contents_g` for that placement only, must be 0 to 1000000 and no more than `capacity_g`, and is refused on a prop with no `container`. It is hashed. The room places its pan with 250 g.

The opening moves and turns with the prop. Water that leaves through it goes along `direction`.

## Not supported yet

Several collision shapes, offset shapes and convex hulls in one prop. The format will take them as more entries in `collision`.
