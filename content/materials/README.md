# materials

What a thing is made of. One folder per material: `material.json`, its textures and `SOURCE.md`.

```json
{
  "id": "oak",
  "name": "Oak",
  "tags": ["wood"],
  "source": "Example numbers for this README, not measurements.",
  "licence": "CC0-1.0",
  "physical": {
    "density": 700.0,
    "friction": 0.5,
    "restitution": 0.2,
    "conductivity": 0.17,
    "specific_heat": 2400.0,
    "ignition_temperature": 573.0,
    "water": { "capacity": 0.3, "release_rate": 0.01 }
  },
  "visual": { "albedo": "albedo.png" }
}
```

Unknown keys are refused, not ignored. A value outside its range is refused with the field named, never clamped. Every number that reaches the simulation is part of the world's state hash.

## Fields

| Field | Unit | Valid range | Required | Read by |
|---|---|---|---|---|
| `id` | | lowercase letters, digits, underscores; starts with a letter; unique | yes | |
| `source` | text | 1 to 512 characters: where the numbers come from | yes | people |
| `licence` | text | 1 to 512 characters: the licence of the numbers (SPDX id) | yes | people |
| `name`, `tags`, `visual` | | a string, an array of strings, an object | no | host and search only |
| `physical.density` | kg/m³ | above 0 to 30000 | yes | rigid bodies |
| `physical.friction` | none | 0 to 10 | yes | rigid bodies |
| `physical.restitution` | none | 0 to 1 | yes | rigid bodies |
| `air_coupling` | W/(m^2 K), heat a vessel or prop of this material exchanges with the room air per square metre of its outside | 0 to 1000 | no. 0 uses the room-wide exchange divisor | the pan's aluminium uses 10 (a placeholder for still air) |
| `physical.conductivity` | W/(m·K) | above 0 to 1000 | no | carried and hashed; no system reads it yet |
| `physical.specific_heat` | J/(kg·K) | above 0 to 20000 | no | carried and hashed; no system reads it yet |
| `physical.ignition_temperature` | K | above 0 to 5000 | no | carried and hashed; no system reads it yet |
| `physical.water.capacity` | kg of water held per kg of dry material | 0 to 10 | no | carried and hashed; no system reads it yet |
| `physical.water.release_rate` | 1/s, fraction of the held water that can leave per second | 0 to 100 | no | carried and hashed; no system reads it yet |

The optional values are measurements. A material without a measurement leaves the field out, and no system may invent a number for a missing one. `source` and `licence` are per file so that every number can be traced; a placeholder says so in `source`, as `default_solid` does.

`water` describes water that a material absorbs and gives back (a towel, a wooden floor). Water that is held in a vessel is a prop's `container`, see `content/props/README.md`. There is no room-wide water.

Physical values change how the world behaves, so a change to one is a simulation change and needs a test like any other.

**Visual** paths are relative to this folder and read only by the host.

The Godot host reads these `visual` keys. A key it does not use is ignored there, and every key is optional; a material with no `visual` block is drawn as a flat colour.

| Key | Unit | Meaning |
|---|---|---|
| `albedo` | file | base colour texture (sRGB) |
| `normal` | file | normal map, OpenGL convention |
| `arm` | file | ambient occlusion in red, roughness in green, metalness in blue |
| `tile_metres` | m | the real-world size one texture repeat covers, above 0; textures are projected in object space so they keep this size on any box |

Texture files are binaries: they go through Git LFS and the folder carries a `SOURCE.md` with where they came from and their licence. A material's physical values and its look are separate halves; copying placeholder physical values from `default_solid` into a new material, as the Poly Haven ones do, is stated in its `source`.
