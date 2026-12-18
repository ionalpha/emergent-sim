# Room look

## Ceiling pendant

The room and net scenes suspend the lamp over the floor centre. The three 100 mm links and collision box still drive the fixture. pendant.gd turns profiles in millimetres for the shade, lining, brass fittings and fluted diffuser. The canopy stays at ceiling height. The prop owns light colour, power, range and offset. The glass follows the source visibility. Record shots/lamp.json to check the finish and swing.

## Room finishes

The four walls each carry one wood mesh and one painted profile. They follow the actual
wall faces, including the mitres. The heat grid can extend beyond the walls. The
skirting stops at the door surround and the threshold spans the reveal. The projecting
window sill has an apron below the existing liner. Profiles scale with the positive
`frame_width` in metres in `room_shell.json`. At 0.06 m the skirting is 100 mm high
and the cornice drops 60 mm.

`joinery` uses a content material and a positive texture tile multiplier. `paint`
sets the cornice and radiator finish. `hardware` colours the door fittings, cabinet
pulls and radiator valves. Tint channels, roughness and metallic are in [0, 1].
The static counter fronts and radiator details follow their prop boxes. The host
builds all these surfaces once. They have no independent collision, heat or input.
Run `ctest --preset windows -R godot.finishes` to check both room and net geometry.

## Interior daylight

The HDR sky remains visible outside. Indoors, indirect sun comes from SDFGI.
The nearest cascade uses 4 cm cells to keep indirect sunlight from bleeding
through the 10 cm shell above the kitchen.
Sky sampling inside SDFGI is off to limit leakage through the shell. The 6.5 m sun
shadow distance covers the room diagonal. Revisit both distances for a larger scene.
The sun's indirect energy affects bounce without increasing direct light on the blinds.
Keep ambient sky injection out of the fog. It produced a bright patch at the
closed ceiling corner. Direct light and bounced light still illuminate the fog.

The player and still captures use a 107.5 degree horizontal view at 16:9. Godot
keeps the vertical angle at 75 degrees on other displays. Authored movie
shots keep their own lenses. Tune highlights with `tonemap_agx_white` for AgX.

Screen-space indirect lighting made the plaster change brightness as the camera
turned. Keep SSAO local to contacts (10 cm radius). Run `ctest --preset windows -R godot.lighting`
to measure the same wall patches while turning at three heights. The test compares
display luminance on a 0 to 1 scale, after 150 frames at each angle. Check the
corner, ceiling, floor, kitchen and window images from `tools/capture.gd` when
changing the lighting or plaster. The test assumes the current 4 by 3 metre room.

Forward+ groups up to 192 sampled dust positions into six haze volumes. bin_metres specifies the horizontal cell size and haze_density the maximum local density. mist_density limits the diffuse fringe over the pan, using room humidity, evaporation and the local wind. The afternoon shot compresses about ten minutes into five seconds.

The Sun sweeps 12 degrees either side of its starting angle over a 180 minute cycle. Both exported settings are in daylight.gd. Motion follows simulation ticks and only affects the view. The tank bed estimates refracted light by comparing the area of neighbouring rays bent by the same four waves used for surface normals. Only direct light crossing the water surface contributes to the pattern. Cabinet wood responds to ordinary scene lighting. The floor reads the film every three ticks while wet. Record look/shots/floor_film.json to inspect the rim and impact ripples. Steam samples the air at the pan opening and shifts the particle plume and local fog together.

## Planar reflections

Forward+ uses layer 20 for the window and tiled panel. Leave it visible to the player.
The capture cameras exclude that layer. Each capture looks through its surface from
the reflected eye, with the near plane on the wall. Only one surface updates per frame.
A stationary eye still sees moving props. Headless runs, other renderers and the
`--no-planar` user argument retain the original glass and bare wall.

The Reflections node in main.tscn reads exported settings in reflections.gd.
counter_back_top is the finite counter-local back edge in metres, slightly clear of
the plaster. backsplash_size is positive width and height in metres. glass_pixels
and tile_pixels are capture bounds in pixels (2 to 512 per axis). moving_hz and
idle_hz are positive finite refresh limits in updates per second per surface.
Glass exposure multiplies captured colour (0 to 4). Glass reflectance and tile glaze are fractions from 0 to 1. The tile shader's
count is positive columns and rows. ceramic and mortar are sRGB colours.

Run Godot with `--path hosts/godot --resolution 1280x720 --disable-vsync -s res://tools/reflection_cost.gd`
and repeat with `-- --no-planar`. Each view warms up for 180 frames and samples 300.
Frame intervals include subviewports. The main viewport GPU timer alone does not.

## Candle and moving air

The fan's power cord links and plug are drawn as their boxes; R pulls the plug
or seats it again.

The Air node in main.tscn draws a candle and a desk fan. The fan is three
simulated bodies (fan_base, fan_head, fan_rotor) joined by motorised hinges in
the room's scene.json; look/fan.gd hides their boxes and hangs the stand, motor
housing, guard and blades on them, so every turn of the head and the blades is
the simulated pose. sim_air_fan gives the jet and the measured rotor speed. Flame lean, light offset
and 24 additive flame particles follow the air sampled at the wick. The particles
share one MultiMesh. Each of the 28 smoke puffs samples the air at its own
position and eases toward that velocity over smoke_response_seconds (seconds).
The trail curls as the local wind changes. In Forward+ the fog stretches along
the puff velocity and thins in proportion to the stretch. The soft particle core
also works without volumetric fog. In Forward+
the sim_air_wake list also leaves fading fog volumes. The candle has no fuel
or extinction model. Steam still follows simulated evaporation. The fan and
candle are original procedural meshes under the repository licence.

Record the fan spinning up and sweeping with the fan.json shot in look/shots using record_shot.py.

Air's exported defaults live in air.gd. counter_offset is a local displacement in metres.
smoke_seconds and wake_seconds are positive lifetimes in seconds. rise_speed is positive in m/s
and reach is a positive distance in metres beyond a body. flame_energy and smoke_density
set light energy and smoke density. flame_seconds controls particle lifetime in
seconds and flame_particle_gain scales particle opacity from zero to one. wake_strength is the fraction of the initial room fog
density that all overlapping wakes together can add. It defaults to 0.5. This keeps a walk
through direct sunlight from producing a white cloud in front of the player.
The window's blinds are simulation bodies (`blinds` in the room's scene.json), drawn like any
other object, so they cast shadows into the sun shafts and swing when something hits them.

Record the counter close-up and room shake from the repository root with
`python -I tools/media/record_shot.py hosts/godot/look/shots/candle.json --out build/candle.gif --verify`.

How the room looks in the Godot host. Presentation only: nothing here changes simulation state,
and collision stays the simulation's solid boxes (a window or doorway stops a character like any
other wall).

| File | Holds |
|---|---|
| `room_environment.tres` | sky (HDRI choice), SDFGI, SSAO, tonemapper and exposure, volumetric fog |
| `../main.tscn` | the sun (colour, energy, position). For simulated props, a prop's `light` block in its `prop.json` makes one, with a bulb, at the prop. |
| `object_looks.json` | per prop id: texture tile scale, tint, roughness; where to find `prop.json` files |
| `room_shell.json` | floor, wall, ceiling, trim and ground materials; window and door size and position |
| `../../../content/props/<id>/prop.json` | which material a prop is made of (`material`) |
| `../../../content/materials/<id>/` | `material.json` and its `visual` block: the PBR textures and their real-world size |
| `../assets/sky/` | the outdoor HDRI and its `SOURCE.md` |

To change a look, edit those files. `extension/src/room_look.cpp` reads them and builds the
meshes; it holds no colours, energies or material ids.

An object's material is not chosen by the host. The simulation reports which prop each object came
from (`sim_world_object_prop`), the host reads that prop's `material` from `prop.json`, and takes
the textures from the material's `visual` block (format in `content/materials/README.md`). A prop
whose material has no textures is drawn as a flat colour from `object_looks.json`.

A scene made from a bundle (`content/scenes/water_room/bundle.json`, set as the `scene_path` of
`SimRoom`) has no prop files, so `sim_world_object_prop` returns an empty id for its objects. The
host draws its shell with the same room look and every body with the `fallback` entry of
`object_looks.json`, which has no material: a plain tinted surface, and one warning in the log. That
includes the water room's glass pane, which therefore draws as an opaque slab over the window until
the bundle names a prop or material the host can read.

Still in code: the structure of a window (trim, glass pane, mullions) and a door (trim, leaf on a
hinge), and the character's visor material in `sim_room.cpp`. Openings are supported on the `+x`
wall (windows) and `+z` wall (doors).

**Openings are a stand-in.** The simulation's collision does not open, so the host draws the door
closed (`leaf_angle_deg` 0) and the window as glass: nothing looks passable that is not. Doors and
windows belong to the simulation (they will let people, heat and air through), so they move to scene
data once the scene loader lands, and the host will draw them from that. `room_shell.json`'s
`openings` list goes away then.

**Material ids are physical materials.** `plaster` (walls, ceiling), `oak_floorboards` (floor, trim,
door leaf), `painted_steel` (radiator), `cotton_terry` (towel), `pine` (crates) and `grass` (the
ground outside) each name a folder under `content/materials/`. The Poly Haven maps are that
material's `visual` block and its `SOURCE.md` names the texture; measured thermal and water values
will join the same `material.json`.

**Heat overlay.** The translucent heat slice is a debug view. It starts hidden; `H` toggles it.

## Pictures and a short film

`tools/capture.gd` takes still pictures and the frame times (`<prefix>_window.png`, `_back.png`,
`_door.png`, `_heat_overlay.png`):

```
Godot --path hosts/godot --resolution 1280x720 -s res://tools/capture.gd -- <output prefix>
```

`tools/movie.gd` plays a shot file with Godot's Movie Maker. `tools/media/record_shot.py` runs it and
turns the frames into a GIF; see `hosts/godot/README.md` for the command.

**Net curtain.** The optional `scene` key in a shot selects the room by id before it enters the tree. `shots/curtain.json` uses the net room. The shader interpolates 102 simulation points on a 65 by 16 mesh, filters the weave by pixel size and draws the embroidery and scallops. The mesh never drives collision.

**Shot file** (`look/shots/<name>.json`). Everything is keyed by simulation step (60 per second), never
by time, so the same file gives the same pictures at any frame rate.

| Field | Unit, range | Meaning |
|---|---|---|
| `name` | text | printed with the end hash |
| `fps` | 1 to 60, whole | frames per second of the recording; steps per frame is 60 / `fps` |
| `warmup_steps` | 0 or more | steps at the start left out of the GIF while global illumination settles |
| `end_step` | 1 or more | the shot ends at the first frame whose step count reaches this |
| `camera` | list, steps ascending | keyframes `{step, eye, look, fov}`; `eye` and `look` are `[x, y, z]` in metres, or `{"character": [x, y, z]}` for an offset from the character's feet; `fov` in degrees; motion between keys is a smoothstep |
| `inputs` | list, steps ascending | `{step, press: KEY}`, `{step, release: KEY}` or `{step, mouse: [dx, dy]}` (pixels). Use `LMB` and `RMB` for mouse buttons. Events arrive just before the named step |
| `stills` | list | `{name, step}`: frames `record_shot.py --stills` saves as pictures |

A step count seen at frame time is odd when `fps` is 30 (two steps per frame), so an input at step 5 is
delivered before the step the room takes next at or after 5.

The showcase is one continuous take of the room in daylight: `V` for third person, `F` shakes the
room and the crates tumble, `W` walks the character into a crate, `H` shows the heat slice with the
radiator warming the air beside it, `H` hides it. The overlay's colour range is data too:
`look/heat_overlay.json` (`cold_c` to `hot_c`, degrees Celsius, `cold_c` below `hot_c`). The radiator
warms the room by about a degree and a half in this time, so the range is narrow.

`python -I tools/media/strip_png.py <png>...` removes metadata from pictures. The GIF is built by
`tools/media/make_gif.py`, which needs ffmpeg on PATH, scales to 640 px wide at 10 fps, builds a
palette, fails if the file is 8 MB or more, and removes all metadata, so the GIF holds no timestamp or
time zone.

The pictures and the GIF are not kept in the repository: they are hosted with the pull request that
shows them.

## Steam over a boiling pan

`steam.json` holds every mapping from a measurement to a picture; the host reads the world and draws, and
writes nothing back. A value outside its range is refused with an error naming the field.

- `intensity`, `humidity`, `plume`, `fog_volume`, `room_haze`, `bubbles`, `fallback`: how the pan's
  boil-off rate (`evaporated_mg:pan`), water temperature and the room's humidity become particles, a fog
  volume and room haze. Without Forward+ there is no fog volume: the `fallback` block gives denser
  particles and an Environment depth fog instead.
- `water`: colour, roughness and density (g/cm3) of the drawn water. Its depth is the measured water
  (`holder:pan`, mg) over the pan's inner floor area.
- `vessel_look` and `hob_look` (metres, colours 0..1): the drawn pan (floor, walls, rim, handle) and the
  hob's element ring and warm light. These are visual-only meshes, sized from the collision shapes in
  `content/props/pan` and `content/props/hob`; the original cylinder for the pan is hidden. The ring glows
  with the hob's switch, eased per step.

Shot files may also set `spawn` (the character's start), `segments` (`steps_per_frame` from a step on, to
compress long stretches; Movie Maker ignores `Engine.time_scale`, so the physics tick rate is raised),
`lights` (`{"step", "node", "on"}`) and `gif_windows` (`{"from", "to"}` steps that go into the GIF). The
E key (hob on or off) is delivered as an input like any other. `shots/steam.json` is the pan shot. Its visible windows run at 60 simulation steps per second. Accelerate only between cuts to avoid aliasing the fan sweep. The 50 mm high pan's 213.676 mm diameter interior fits 1.5 L below the lip.
