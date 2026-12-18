# props

One folder per object, holding everything about it: `prop.json`, its mesh, its textures and `SOURCE.md`. Moving or deleting a prop touches one folder.

Group props into subfolders however browsing is easiest (`doors/`, `furniture/`). The path means nothing to the loader; the id in `prop.json` is what everything refers to.

```json
{
  "id": "crate",
  "name": "Crate",
  "tags": ["furniture"],
  "material": "default_solid",
  "aspects": {
    "body": {
      "static": false,
      "continuous": true,
      "collision": [{ "box": { "half": [0.15, 0.15, 0.15] } }],
      "convex_radius": 0.01
    }
  },
  "visual": { "mesh": "crate.glb" }
}
```

A prop is an id, a material and a set of **aspects**: named blocks, each describing one thing the object can do. What a prop does comes only from its aspects and its material, never from its name.

- **Simulated aspects** (`body`, `heater`, `container`, `fan`): read by the system that owns them and part of the world's state hash. Collision is simple shapes, never the render mesh, so `sim/` never parses a mesh format. Mass is not a field: it is the collision volume times the material's density.
- **Host aspects** (`light`) and `visual`: checked when the scene loads, then read only by the host. They never change how the world steps or hashes. Paths in `visual` are relative to this folder.

## Aspects

| Aspect | Owner | What it gives the prop | Required |
|---|---|---|---|
| [`body`](#body) | `rigid_bodies` | a box or cylinder that collides, falls and can be pushed, or stays put | yes |
| [`fan`](#fan) | `air` | a rotor that blows air in proportion to how fast it turns | no |
| [`power`](#power) | `power` | ports that supply or draw electric power through cables | no |
| [`heater`](#heater) | `heater` | heat at a fixed power, into the air or into what rests on it, optionally switched | no |
| [`container`](#container) | `moisture` | liquid water held inside, with an opening it leaves by | no |
| [`light`](#light) | host | a light the host draws at the prop | no |

Each aspect has exactly one owner, which declares it in its `system.cmake` (`ASPECTS`), reads and checks its block, and keeps the per-object data for it. The loader only hands each block to its owner: a block no system owns is refused (`prop <id>.aspects.<name>: no system owns an aspect called ...`), and a bad field is refused by its owner with the field named (`prop <id>.aspects.<name>.<field>`). Adding a new capability means a new aspect in one system and a section here; the loader does not change.

Systems never read each other's aspects. A system that needs another's data gets it through world data, as with any other state.

## extends

A prop may name another prop as its base and list only what differs:

```json
{ "id": "crate_heavy", "extends": "crate", "material": "oak_floorboards" }
```

- The prop gets its base's `material` and every aspect block, unless it gives its own.
- A block the prop gives replaces the base's whole block of that name. Fields are not merged inside a block, so a block always reads as written.
- A base may extend another base; the nearest prop that gives a value wins.
- A base that does not exist, or a chain that loops back on itself, is refused with the chain named.
- After `extends` is resolved every prop must have a `material` and a `body`.

Meshes are glTF binary (`.glb`). Store source files (`.blend`) beside them if they are worth keeping; both go through Git LFS and the folder needs a `SOURCE.md`.

Unknown keys are refused, not ignored. A value outside its range is refused with the field named, never clamped. Every number that reaches the simulation is part of the world's state hash.

## Fields

| Field | Unit | Valid range | Required |
|---|---|---|---|
| `id` | | lowercase letters, digits, underscores; starts with a letter; unique | yes |
| `extends` | | the id of another prop | no |
| `material` | | the id of a material | yes, unless a base gives it |
| `aspects` | | an object of the aspect blocks above, by name | yes, unless a base gives `body` |
| `name`, `tags`, `visual` | | a string, an array of strings, an object | no |

## body

Owned by `rigid_bodies`. The prop's solid shape and how it moves. A scene hangs a non-static prop from a chain the same way it places any other (see `chains` in the scene format).

| Field | Unit | Valid range | Required |
|---|---|---|---|
| `static` | | `true` (never moves) or `false` | yes |
| `continuous` | | `true` asks for continuous collision detection (fast, small bodies). Only for `static: false`. | yes |
| `collision` | | one box or local Y cylinder | yes |
| `collision[0].cylinder.radius`, `half_height` | m, radius and half height | above 0 to 100 | for cylinders |
| `collision[0].box.half` | m, half extents on each axis | above 0 to 100 | yes |
| `convex_radius` | m, rounding of the box edges | 0 to 100, and no more than the smallest half extent | yes |

## fan

Owned by `air`. A fan rotor: the air system blows a jet from the prop's centre along `outlet`, at a speed in step with the rotor's measured speed. The rotor does not turn by itself: the scene must hinge it to something with a motor (see `joints` in the scene format), or the world is not created. Switched off, it coasts down and the jet fades with it; jammed, it blows nothing.

```json
{ "fan": { "outlet": [-1, 0, 0], "speed_m_s": 1.2, "rated_rad_s": 40 } }
```

| Field | Unit | Range | Required |
|---|---|---|---|
| `outlet` | the way the air leaves, in the prop's own frame; normalised when read. Put it along the hinge axis, so the spin does not swing it. | three numbers from -1000 to 1000, not all zero | yes |
| `speed_m_s` | m/s at the rotor when it turns at `rated_rad_s` | 0 to 12 | yes |
| `rated_rad_s` | rad/s | above 0 to 47 | yes |

The jet's speed is `speed_m_s * |measured rotor speed| / rated_rad_s`. A fan on a static prop is refused. The shipped desk fan is three props, `fan_base`, `fan_head` and `fan_rotor`, joined in the room's `joints`.

## power

Owned by `power`. The prop's electric ports. A scene's `cables` connect a load port on one prop to a source port on another; while the cable's plug is seated, both ports are in one network. Each step, every network pools its sources' watts and serves its loads from the highest priority down, in port order within a priority, each load taking all it asks or all that is left. A load's prop gets the share of its asked watts that it was given. A joint motor that names the prop in `powered_by` (see `joints` in the scene format) runs only while that share is above zero, with its torque scaled by it.

```json
{ "power": { "ports": [{ "id": "motor", "role": "load", "watts": 45, "priority": "normal" }] } }
```

| Field | Unit | Valid range | Required |
|---|---|---|---|
| `ports` | | 1 to 8 entries | yes |
| `ports[].id` | | a name, unique within the prop; a cable end names it as its `port` | yes |
| `ports[].role` | | `source` (gives power: a socket) or `load` (draws it: a motor) | yes |
| `ports[].watts` | W, whole number: what a source can give or a load asks | 1 to 1000000 | yes |
| `ports[].priority` | | `low`, `normal`, `high` or `critical`; loads only | yes for a load, refused for a source |

A cable whose appliance port is not a load, or whose socket port is not a source, is refused when the world is created. Voltage, current and breakers are not modelled yet: a source that is asked for more than its watts serves the higher priorities and starves the rest.

## heater

Owned by `heater`. A prop that gives off heat at a fixed power: a radiator, a hob, a stove. One block covers every kind. The old `heat_source` and `hob` blocks are gone; they are refused as unknown keys.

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
| `warms` | `"air"`: the heat goes into the heat grid cell the prop's centre is in (the scene may place at most one such prop, and it must be inside the grid). `"resting"`: the heat goes into each loose box or cylinder resting on the top face, `power_w` to each. | `air` or `resting` | yes |
| `max_c` | degrees Celsius. For `air`, the source cell is never warmed past it. For `resting`, a resting object is never warmed past it. Absent: no limit. | -100 to 1000 | no |
| `switch` | a character may turn the heater on and off with `sim_world_input_heater`. A switched heater starts off. Absent: always on, and the input is refused. | an object | no |
| `switch.reach_m` | m, farthest a character's centre may be from the heater's centre and still switch it | above 0 to 100 | yes, if `switch` is given |
| `contact_m` | m, how far above or below the top face an object's bottom face may be and still count as resting | above 0 to 1 | yes for `resting`, refused for `air` |

For an `air` heater the loader converts watts to degrees per step for the scene's cell size: `power_w * 1000 / 60 / (cell_size^3 * 1206000)`, where 1206000 mJ per cubic metre per kelvin is the heat capacity of air. A result above 100 degrees per step is refused. A switch applied in one step reaches the air in the next.

An unknown key, a value outside its range, or a heater on a prop whose body is not `"static": true` is refused with an error naming the field (`prop <id>.aspects.heater.<field>`). The heater block is part of the world's state hash.

## light

A host aspect: the simulation checks the block when the scene loads, then drops it. A light the host draws at the prop. The simulation never reads it and the hash does not cover it, so the same scene with a different `light` block steps and hashes identically. A host that draws lights makes one per prop that has the block.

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

Owned by `moisture`. A prop that holds liquid water: a glass, a jug, a kettle. Water in this world is always held by something, never a room-wide pool, so that breaking the glass or tipping the jug can spill it. The moisture system reads it: the water starts in the vessel, the opening is where vapour and spill leave, and a vessel on a hot surface warms its water and boils it at 100 C.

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
| `exposed_area_cm2` | effective area exchanging heat with air in square centimetres, including any handle | integer 1 to 1000000 | no, defaults to the collision surface |
| `opening.at` | m, in the prop's own frame (origin at the centre of the collision box, axes as the box) | each component within the box's half extent on that axis | yes |
| `opening.direction` | the way water leaves, in the prop's own frame; normalised when read | three numbers from -1000 to 1000, not all zero | yes |

The pan keeps its original 920 cm² exchange area as a lumped estimate. The hob covers the base. The cylinder radius of 112.838 mm gives a base area of about 400 cm². The estimate stays fixed while carried. The dry mass remains 1.62 kg through the shell material's effective density.

A scene may start one placement with its own amount: `{ "prop": "pan", "at": [...], "contents_g": 250.0 }`. The number replaces the prop's `contents_g` for that placement only, must be 0 to 1000000 and no more than `capacity_g`, and is refused on a prop with no `container`. It is hashed. The room places its pan with 250 g.

The opening moves and turns with the prop. Water that leaves through it goes along `direction`.

## Not supported yet

Several collision shapes, offset shapes and convex hulls in one prop. The format will take them as more entries in `collision`.
