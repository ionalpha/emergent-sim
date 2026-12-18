# scenes

A scene is a place a session can load: the room, the museum. One folder per scene, holding `scene.json` and anything only that scene uses.

```json
{
  "id": "room",
  "name": "The room",
  "grid": { "cells": [16, 10, 12], "cell_size": 0.25 },
  "heat": { "ambient": 16.0, "conductivity": 1, "divisor": 8 },
  "physics": { "gravity": [0.0, -9.81, 0.0], "foreign_material": "default_solid" },
  "air": { "exchange_divisor": 1000 },
  "shell": { "material": "default_solid", "thickness": 0.1, "convex_radius": 0.01 },
  "place": [
    { "prop": "radiator", "at": [0.875, 0.375, 0.125] },
    { "prop": "towel", "at": [1.0, 1.4, 0.6], "rotation": { "axis": [0, 0, 1], "radians": 0.3 } }
  ]
}
```

`content/scenes/room/scene.json` is the shipped room, in full. [`water_room/bundle.json`](water_room/README.md) is the same room as one self-contained file with water behaviour (towel, wet pane, humid air), used by experiments and the Godot causality test. A new object in a scene is a new prop folder (`prop.json`, a mesh with `SOURCE.md`) and one line in `place`, with a test; no C++ changes.

Unknown keys are refused, not ignored. A value outside its range is refused with the field named, never clamped. Every number below reaches the simulation and is part of the world's state hash, so two machines with different content differ at the first hash check, not silently later.

## Fields

| Field | Unit | Valid range | Required |
|---|---|---|---|
| `id` | | lowercase letters, digits, underscores; starts with a letter; unique | yes |
| `name`, `tags` | | a string, an array of strings | no |
| `grid.cells` | cells on x, y, z | three whole numbers, 1 to 512 each | yes |
| `grid.cell_size` | m, edge of a heat cell | above 0 to 100 | yes |
| `heat.ambient` | degrees Celsius | -273.15 to 5000 (stored in 16.16 fixed point) | yes |
| `heat.conductivity` | heat kernel k, whole number | 0 to `SIM_HEAT_MAX_CONDUCTIVITY` | yes |
| `heat.divisor` | heat kernel divisor, whole number | 1 and up, and more than 6 times `conductivity` or the kernel is unstable | yes |
| `physics.gravity` | m/s², x, y, z | each from -1000 to 1000 | yes |
| `physics.foreign_material` | | the id of a material, used for the body that stands in for a character | yes |
| `air.exchange_divisor` | steps a prop takes to trade a share of its temperature difference with the air, whole number | 2 to 1000 | no; absent uses `content/defaults/moisture.json` (8) |
| `shell.material` | | the id of a material | yes, if `shell` is given |
| `shell.thickness` | m, wall thickness | above 0 to 10 | yes, if `shell` is given |
| `shell.convex_radius` | m | 0 to 10, and no more than the smallest half extent of a shell box | yes, if `shell` is given |
| `place` | | at most 4096 entries | yes (may be empty) |
| `place[].prop` | | the id of a prop | yes |
| `place[].at` | m, world position of the prop's centre | each from -1000 to 1000. A prop with an air `heater` must be inside the grid; its cell becomes the heat source (at most one such prop per scene). | yes |
| `place[].rotation.axis` | direction, normalised when read | three numbers from -1000 to 1000, not all zero | yes, if `rotation` is given |
| `place[].rotation.radians` | radians about `axis` | -64 to 64 | yes, if `rotation` is given |
| `place[].name` | what a joint calls this placement | lowercase letters, digits, underscores; starts with a letter; unique in the scene; not `world` | no |

`chains` is optional: lamps hung from a fixed point on a chain of rigid links. Each entry makes `links` link bodies and one lamp body, created after every `place` entry, links top to bottom and then the lamp. They appear in the object table as `SIM_OBJECT_CHAIN_LINK` for each link and `SIM_OBJECT_PROP` for the lamp, which is an ordinary prop with a non-static `body`; a host lights it from its `light` aspect.

| Field | Unit | Valid | Required |
|---|---|---|---|
| `chains` | | at most 16 entries | no |
| `chains[].anchor` | m, world point the top of the chain is fixed to | inside the grid | yes |
| `chains[].links` | count | 1 to 64 | yes |
| `chains[].link_length` | m, joint to joint | above 0, at most 10 | yes |
| `chains[].link_half_width` | m, half the side of a square link | above 0, at most 1 and at most half `link_length` | yes |
| `chains[].link_mass` | kg per link | above 0, at most 100 | yes |
| `chains[].link_material` | id of a material (friction, restitution of a link) | | yes |
| `chains[].lamp` | id of a non-static prop hung from the last link | | yes |
| `chains[].joint` | `point` (ball joints) or `swing_twist` | | yes |
| `chains[].swing_limit` | radians, cone half angle and twist limit | 0 to 1.5; required for `swing_twist`, refused for `point` | see left |
| `chains[].damping` | 1/s, linear and angular damping of every body in the chain | 0 to 10 | yes |

A chain whose lamp would hang at or below the floor is refused. A scene without `chains` hashes as it did before the field existed.

`blinds` is optional: slatted blinds, each slat hung on two cords from a fixed rail. Each cord is a chain of links, one per slat. For each slat, top to bottom, the world gets its two cord links (`SIM_OBJECT_CHAIN_LINK`, the one at -`along` first) and then the slat (`SIM_OBJECT_PROP`), after every chain. A link's top joins the rail (fixed to the world) or the slat above; the slat joins the bottom of both links. The rail itself is not part of the entry: place a static prop there if it should be seen or collide.

| Field | Unit | Valid | Required |
|---|---|---|---|
| `blinds` | | at most 16 entries | no |
| `blinds[].top` | m, world point at the middle of the rail | inside the grid | yes |
| `blinds[].along` | `x` or `z`: the world axis the slats run along | | yes |
| `blinds[].slat` | id of a non-static prop, its long side on its own x | | yes |
| `blinds[].slats` | count | 1 to 64 | yes |
| `blinds[].pitch` | m, cord length from the rail to the first slat and from slat to slat | above 0, at most 1, and more than twice a slat's half height plus half width | yes |
| `blinds[].tilt` | radians, each slat's turn about its long axis as hung | -1.5 to 1.5 | yes |
| `blinds[].cord_inset` | m, from each end of a slat to its cord | 0 to less than half the slat's length | yes |
| `blinds[].link_half_width` | m, half the side of a square cord link | above 0, at most 1 and at most half `pitch` | yes |
| `blinds[].link_mass` | kg per cord link | above 0, at most 100 | yes |
| `blinds[].link_material` | id of a material | | yes |
| `blinds[].joint`, `blinds[].swing_limit` | as for `chains` | | as for `chains` |
| `blinds[].damping` | 1/s, linear and angular damping of every body in the blind | 0 to 10 | yes |

A blind whose bottom slat would reach the floor is refused. With `point` joints a slat turns freely about the line through its two cords, so a blind that should keep its tilt uses `swing_twist`. A scene without `blinds` hashes as it did before the field existed.

`joints` is optional: hinges between two named placements, or a placement and the world, each with an optional motor. Anything that turns under its own power (a fan's rotor, its oscillating head, a motorised valve or door) is placed bodies joined by hinges, and the physics moves it: a motor applies torque up to its limit, so a driven body spins up, coasts when switched off, and stalls when something is in its way. Joints are created after the blinds, in file order. Every set of bodies joined to each other, directly or through other joints, stops colliding with itself so a hinge's two bodies never fight their own constraint; they still collide with everything else.

```json
{ "type": "hinge", "a": "fan_head", "b": "fan_rotor", "at": [3.56, 1.09, 0.44], "axis": [-1, 0, 0],
  "friction_n_m": 0.02,
  "motor": { "mode": "speed", "speed_rad_s": 40, "max_torque_n_m": 0.12, "on": true, "switch": { "reach_m": 1.5 } } }
```

| Field | Unit | Valid | Required |
|---|---|---|---|
| `joints` | | at most 256 entries | no |
| `joints[].type` | `hinge` | | yes |
| `joints[].a` | the `name` of a placement, or `world` | | yes |
| `joints[].b` | the `name` of a placement whose prop is not static; not `world`, not `a` | | yes |
| `joints[].at` | m, a world point on the hinge axis, as placed | each from -1000 to 1000 | yes |
| `joints[].axis` | direction in world space, normalised when read; `b` turns about it right-handed | three numbers from -1000 to 1000, not all zero | yes |
| `joints[].limits_rad` | rad, `[lowest, highest]` turn of `b` from where it was placed | each from -pi to pi, lowest first | no; absent turns freely |
| `joints[].friction_n_m` | N m, torque resisting the turn: what slows a coasting body | 0 to 1000 | no (0) |
| `joints[].motor.mode` | `speed`: turn `b` at a set speed. `sweep`: swing `b` back and forth across a range | | yes, if `motor` is given |
| `joints[].motor.speed_rad_s` | rad/s, the target speed | -47 to 47 (the physics engine caps a body's angular speed at about 47) | `speed` only |
| `joints[].motor.rate_rad_s` | rad/s, how fast the sweep moves its target | above 0 to 47 | `sweep` only |
| `joints[].motor.range_rad` | rad, `[lowest, highest]` the sweep turns between | inside `limits_rad`, which a sweep needs | `sweep` only |
| `joints[].motor.geared_to` | the `name` of a placement turned by a `speed` motor. The sweep's rate is scaled by that motor's measured speed over its target, as a crank off a rotor would: no spin, no sweep. | | no; `sweep` only |
| `joints[].motor.max_torque_n_m` | N m, the most the motor applies. A `speed` motor applies it at rest (stall torque), falling linearly to zero at `speed_rad_s`, so it eases into speed and brakes above it, as an electric motor does. | above 0 to 1000 | yes, if `motor` is given |
| `joints[].motor.on` | whether the motor runs as the world is created | `true` or `false` | yes, if `motor` is given |
| `joints[].motor.powered_by` | the `name` of a placement whose prop has a `power` load port. The motor runs only while the power system gives that prop a share of its watts, with its torque scaled by the share: unplugged, it acts as switched off. | | no; absent runs without power |
| `joints[].motor.switch.reach_m` | m: a character whose centre is this close to `b` may switch the motor with `sim_world_input_drive`. Absent: only a world event may. | above 0 to 100 | no |

A body takes at most one motor. Switched off, a `speed` motor lets its body coast against `friction_n_m`; a `sweep` holds where it is. Each motor's measured angle and speed are read with `sim_world_drive` (`sim/rigid_bodies.h`). A scene without `joints` hashes as it did before the field existed.

`cables` is optional: power cords from an appliance to a wall socket, built by `rigid_bodies` and read by `power`. Each entry makes `links` cord links (`SIM_OBJECT_CHAIN_LINK`) and then the plug (`SIM_OBJECT_PROP`), after every blind. The cord is laid along the path from the appliance point through `via` to the socket point, and the plug lies on the last stretch with its tip in the socket, seated. Both ends must be placed props with a `power` aspect (see the props README).

| Field | Unit | Valid | Required |
|---|---|---|---|
| `cables` | | at most 16 entries | no |
| `cables[].appliance.place` | | index into `place` of the appliance | yes |
| `cables[].appliance.at` | m, in the appliance's frame: where the cord leaves it | each axis within the prop's half extent plus 0.05 | yes |
| `cables[].appliance.port` | | the id of a `load` port of the appliance | yes |
| `cables[].socket.place`, `.at`, `.port` | as for `appliance`; the placement's prop must be static and the port a `source` | | yes |
| `cables[].via` | m, world points the cord passes through as laid, appliance to socket | at most 8, each inside the grid | no |
| `cables[].links` | count | 1 to 64 | yes |
| `cables[].link_half_width` | m, half the side of a square link | above 0, at most 0.1, and less than half a link's length | yes |
| `cables[].link_mass` | kg per link | above 0, at most 100 | yes |
| `cables[].link_material` | id of a material | | yes |
| `cables[].plug` | id of a non-static prop | | yes |
| `cables[].damping` | 1/s, linear and angular damping of the links and plug | 0 to 10 | yes |
| `cables[].break_force_n` | N, the pull on the seat over one step that takes the plug out | above 0, at most 100000 | yes |
| `cables[].reach_m` | m, how near a character's centre must be to the plug to pull or seat it | above 0, at most 100 | yes |
| `cables[].seat_m` | m, how near the plug's tip must be to the socket point to seat it | above 0, at most 10 | yes |
| `cables[].seat_speed_m_s` | m/s, how fast a character carries the plug to the socket to seat it | above 0, at most 10 | yes |

The cord's length is the length of the laid path less the plug: the appliance can move no farther from the plug than that. A path too short for the plug and its links is refused when the world is created. A scene without `cables` hashes as it did before the field existed.

`shell` is optional: the room's six walls, floor and ceiling as boxes around the grid. Objects appear in the world's object table in this order: the shell boxes, then the entries of `place` in file order, then chains, blinds and each cable's links and plug, then characters as they are added. Joints add no objects.

## Net curtains

`curtains` accepts up to 16 sheets. Each adds one object after the cables. Every field below is required. See [net](net/scene.json) for a panel behind the blinds. The top row is fixed in world coordinates. Rails are separate props.

| Field | Unit and range |
|---|---|
| `top` | Centre of the top edge, XYZ metres. The rest sheet including folds must fit inside the grid. |
| `width` | 0.2 to 4 m along Z |
| `drop` | 0.1 to 2 m downward |
| `fold` | 0 to 0.05 m of alternating depth along X |
| `kg_m2` | 0.02 to 2 kilograms per projected square metre |
| `drag` | 0 to 30 per second, velocity response to local moving air |
| `damping` | 0 to 20 per second, linear damping |
| `shear`, `bend` | 0 to 0.1 m/N, Jolt distance constraint compliance |

## Not supported yet

- `generate`: run a generator with a structure type, a theme and a seed. Its output will be the same kind of placement list.
- `exhibits`: include other scenes by id, so each museum exhibit can also be loaded and tested on its own.

Both are refused as unknown keys until they exist, so a file cannot appear to work while ignoring them.

How a session runs (play, spectate, replay, benchmark) is a mode, not part of the scene.
