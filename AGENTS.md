# AGENTS.md

Rules for every change to this repository, whether a person or an AI agent wrote it. `tools/guards/check.py` enforces the structural ones, CI runs the rest, and a reviewer checks what neither can.

## Commands

```
cmake -P tools/bootstrap.cmake          # once: pinned Godot and Slang into .deps/, installs the pre-push hook
cmake --preset windows                  # or linux
cmake --build --preset windows
ctest --preset windows                  # everything, including GPU parity
ctest --preset windows -L guards        # just the guards (about a second)
python tools/guards/check.py            # the same guards without CMake
build/windows/hosts/headless/Release/sim_headless --steps 600   # the simulation with no engine
```

Run the full `ctest` before you open a pull request. CI runs the guards on every pull request. The Windows and Linux builds (all tests except the GPU ones, which need a graphics device, and the cross-platform hash check) run when started by hand from the Actions tab, so your local `ctest` is the build check for most pull requests.

Godot runs that nobody plays (tests, scripted runs, screenshots, recordings) open their window off screen and never take focus: `HostWindow` in `hosts/godot/extension/src/host_window.hpp` does it. Prefer `--headless` when nothing needs rendering. Never pass `-- --play` from a script; it brings the window to the front and captures the mouse.

## Layout

```
sim/                      the simulation library. No engine code, ever.
  include/sim/            the whole public C API, one header per area:
    sim.h                   the world: create, step, hash, objects, queries
    compute.h               the GPU interface a host implements
    <system>.h              a system's own inputs and reads (heat.h, rigid_bodies.h, ...)
  core/                   maths, hashing, grid indexing. No simulation meaning.
  scene/                  the scene description a world is created from, and the JSON loader
  world/                  what systems share: object table, inputs, pushes, collision queries
  systems/<name>/         one aspect of the simulation: system.cmake, README.md, code, tests/
  gen/<name>/             a deterministic generator that outputs a scene description (planned)
net/                      multiplayer sessions over the public API: seats, inputs, hashes, snapshots (planned)
docs/                     design documents: multiplayer.md
content/                  scenes, structure types, themes, props, materials. See content/README.md.
hosts/                    programs that run the simulation
  godot/                  Godot 4.8 project and its GDExtension
  headless/               a console program that links only sim/
tests/world/              tests of the world as a whole
tools/guards/             the repository guards and their selftests
```

## The dependency rules

| Code in | May include |
|---|---|
| `sim/include/sim/` | other public headers, `<stdint.h>`, `<stddef.h>`. Plain C. |
| `sim/core/` | `core/`, the C++ standard library |
| `sim/scene/` | `core/`, `scene/`, the public API |
| `sim/world/` | `core/`, `scene/`, `world/`, the public API |
| `sim/systems/<s>/` | `core/`, `scene/`, `world/`, the public API, its own files, and libraries named in its `LINK` |
| `sim/gen/<g>/` | `core/`, `scene/`, the public API, its own files |
| `hosts/`, `tests/` | the public API (`sim/*.h`) only, plus their engine |
| `net/` (planned) | the public API (`sim/*.h`) and the C++ standard library. No engine, no sockets. |

Systems never include each other. They talk only through world data:

- **Objects.** Anything with a place and a shape is a row in the object table. The system that added it owns it, and only the owner writes its pose. Any system can read any row.
- **Queries.** One system answers raycasts and capsule sweeps (`world/queries.hpp`). Others ask; none of them knows which system answered.
- **Pushes.** A system that wants to move something it does not own leaves a push in `world/pushes.hpp`. The owner applies it in the same step.

If two systems need something none of these carry, add it to `world/` as data both can see. A function call from one system into another is the thing this layout exists to prevent.

## Adding a system

A system is a directory under `sim/systems/`. Nothing else lists systems: the build finds every `system.cmake` and generates the step table from them.

1. `system.cmake` calls `sim_system(NAME <dir name> PHASE <0..9999> SOURCES ... TESTS ...)`. `PHASE` sets the step order; existing phases are heat 100, characters 150, rigid_bodies 200. Add `KERNELS` for Slang kernels and `LINK` for a third-party library only this system may use.
2. `README.md` says, in this order: what the system simulates, its state, what it reads from and writes to the world, its inputs, how it steps, its invariants, how it behaves in multiplayer (a `- **Multiplayer:**` entry, see below), and its C API. Look at `sim/systems/heat/README.md`.
3. `tests/` has at least one test that fails without the system.
4. A public header, if the system takes inputs or exposes reads of its own, goes in `sim/include/sim/<name>.h`, never inside the system directory.
5. Every byte of private state that can change a later step goes into `hashState`. Restore that same state in `restoreFrom` on a fresh system in an identical scene. Rebind any borrowed pointers to the destination.
6. Declare shared resource ownership, producers and consumers in [the system contract](docs/contracts.md). Exercise the system in a snapshot test with live state and queued input. Compare hashes over subsequent steps.

## Determinism

The same inputs give the same state hash on every machine and every run. Co-op, replays and bug reports all depend on it.

- Simulation state is integer fixed point (16.16) wherever a system can manage it. Float code uses only `+ - * /` and `sqrt`, which IEEE 754 rounds exactly. The build turns off fused multiply-add (`/fp:precise`, `-ffp-contract=off`).
- No wall clock, no unseeded randomness, no environment variables and no iteration over unordered containers inside `sim/`. The guards reject each of these.
- Every change from outside comes in as an input naming its actor (a character id, or `SIM_NO_OBJECT` for the world). Inputs are validated: a NaN, an unknown flag or a missing id is refused and changes nothing.
- A camera, a spectator or a debug view never sends inputs, so watching cannot change the outcome.
- The world hashes its own state; each system hashes its private state. Two worlds with equal hashes must step identically. If you add state and forget to hash it, the determinism tests in `tests/world/` will not catch the divergence until it reaches a player.

## Multiplayer

The simulation is built for several people at once from the start, and [docs/multiplayer.md](docs/multiplayer.md) is the model. Machines share inputs, never state: every machine runs the whole simulation, inputs are stamped with the step they apply on and ordered by seat, and a joiner or a machine that falls out of step loads a snapshot. The parts that are not built yet are listed at the end of that page. Until they are, every change keeps them possible:

- **Every change from outside is an input.** A new player action is a new input kind with a typed C function that validates it. Never a call that writes state directly, never something a host computes and pushes in.
- **Snapshot what you hash.** Snapshots will write exactly the bytes `hashState` covers, so state outside the hash is state a joiner never receives.
- **Ids, not pointers.** State names objects by `SimObjectId`. Addresses, library handles and anything that depends on allocation order stay private and out of the hash.
- **Decide whose input it is.** An input that acts through a character belongs to the seat that controls that character. An input with `SIM_NO_OBJECT` is a world event, which only the session's host sends.
- **Derived and local state stay in the host.** What a player sees (blended poses, particles, sound, the camera) is computed from simulated state on each machine and never sent. If two players must agree on it, it belongs in `sim/`.
- **No system sends anything.** Nothing in `sim/` knows the network exists. A system that seems to need its own message is missing an input or a piece of simulated state.

Each system's README has a `- **Multiplayer:**` entry: its inputs and which seat may send them, any state a joiner needs beyond the snapshot, and any derived state it expects the host to draw. The guards reject a system README without one.

## Hosts and engines

`sim/` runs in any engine that can call C. A host is the adapter between an engine and the C API. It provides:

- **Input:** turns devices into `sim_world_input_*` calls for the characters it controls.
- **Drawing:** reads objects with `sim_world_object_*` and draws them. Blend `sim_world_object_previous_pose` into `sim_world_object_pose` by how far you are into the next step to draw smoothly above 60 Hz.
- **GPU compute (optional):** implements `SimComputeHost` in `sim/compute.h` with the engine's GPU calls. The simulation decides what to create and dispatch; the host only does it. `hosts/godot/extension/src/rd_compute.cpp` is the Godot version, about 180 lines.

A host never writes simulation state except through inputs, never reads anything outside `sim/include/sim/`, and never runs its own physics on simulation objects. `hosts/headless` is the reference: if a feature cannot be driven from there, it has leaked into an engine.

To add an engine, add `hosts/<engine>/` with its own `CMakeLists.txt`, an `option(SIM_BUILD_<ENGINE>)` in the root `CMakeLists.txt`, and a test that runs a scripted session and prints the state hash. That hash must equal the headless host's for the same inputs.

## Content, scenes and modes

The loader exists (`sim/scene/`, `sim/include/sim/scene.h`); the first generator does not. A host reads the content files, hands the bytes to `sim_scene_load`, and creates the world from the scene. The room is `content/scenes/room/scene.json`. A host may instead hand one bundle file (`content/scenes/water_room/bundle.json`, with water behaviour) to `sim_world_create_scene`; experiments and replay use it. Both routes build bodies the same way. `content/README.md` and the README in each content folder give the formats and every field's unit and range.

- **A scene** is a place (the room, the museum) in `content/scenes/<id>/scene.json`. It places props, runs generators, and may include other scenes, so each museum exhibit can also load and be tested alone.
- **Generation** combines three independent choices: a structure type (`content/structures/`), a theme (`content/themes/`) and a seed. The generator in `sim/gen/` outputs roles (door, wall run, pipe); the theme fills each role with a prop. Never nest one choice inside another's folder.
- **Ids, not paths.** Every content file names its own id and every reference uses it, so content folders can be reorganised without breaking anything.
- **Physical and visual halves.** The simulation reads collision, mass and material values. Meshes and textures are for the host. `sim/` never parses a mesh and never opens a file: hosts hand it bytes.
- **Binary files** go through Git LFS and sit beside a `SOURCE.md` with their origin and license.
- **A mode** is how a session runs: play, spectate, replay or benchmark. It is not part of the scene.

Presentation belongs to the host. Anything that changes simulation state belongs to the scene data or the inputs.

## Data, not constants

Every value someone might want to tune is data. Code holds what determinism and correctness depend on, and nothing else.

| Stays in code | Is data |
|---|---|
| Fixed-point formats, step order, what goes into the state hash | Material values: density, conductivity, specific heat, how much water a material holds and how fast it lets go |
| Conservation bookkeeping: how an amount moves without being created or lost | Rates, thresholds and sizes: walk speed, gravity, the grid's cell size, a radiator's output |
| Input validation, and the limits that keep the simulation safe (the largest grid it will allocate) | Generator parameters, themes, which prop fills which role |
| The form of each rule: how heat conducts, how water condenses | Host presentation: lighting, the visual material drawn for each material id, input bindings |

- **Simulation data is part of the world.** A value that can change what the simulation does arrives in the description the world is created from, never from a file the simulation reads for itself. It goes into the state hash, so two machines loaded with different data disagree at join and refuse to start, instead of drifting apart later.
- **Refuse bad data; never clamp it.** A value outside its documented range, a NaN or an unknown key is refused with an error naming the field. Clamping hides the mistake.
- **Defaults are data too.** A default lives in `content/`, so changing it is a data change a reviewer can see in the diff.
- **Every field documents its unit and valid range** in the README of its format.
- **Moving a constant into data is its own pull request.** The room's grid, gravity, heat settings, shell and radiator are in `content/` now. `sim/systems/characters/characters.cpp` still holds walk speed, jump speed and its own gravity as constants; they move to data in their own pull request.

## Tests and evidence

- Every change ships with a test. A bug fix ships with a test that fails before the fix and passes after; say in the pull request that you saw it fail.
- System tests drive the system through the public C API in a world that has every other system too.
- A claim about performance needs a measurement in the pull request: what you ran, on what hardware, before and after.
- Do not weaken a test to make it pass. If a test is wrong, fix it in its own commit and say why.

## Guards

`tools/guards/check.py` runs in the pre-push hook, in CTest (`-L guards`) and in CI:

| Rule | What it rejects |
|---|---|
| `engine-free` | an engine or third-party header in `sim/`, except a library in that system's `LINK`; anything but the standard library in `hosts/headless` (which may also read files with `<filesystem>` and `<fstream>`; `sim/` may not) |
| `layers` | an include that breaks the table above |
| `no-cross-system` | a system or generator including another system or generator |
| `hosts-public` | a host or test reaching past the public API |
| `determinism` | `rand`, clocks, `getenv`, unordered containers, threads, transcendental maths, `fma`, `long double` in `sim/` code |
| `system-layout` | a system without `system.cmake`, `README.md` or `tests/`, or whose README has no `- **Multiplayer:**` entry; a generator without `README.md` or `tests/`; a public header that names no system (`sim.h`, `compute.h` and `scene.h` excepted) |
| `content-id` | a `.json` under `content/` without a well-formed `"id"`, or with one already used |
| `content-files` | a binary under `content/` whose type is not stored with Git LFS, or with no `SOURCE.md` beside it |
| `deferred-work` | `TODO`, `FIXME`, `XXX`, `HACK`. Open an issue instead. | <!-- guard: allow deferred-work (lists the markers) -->
| `whitespace` | CRLF, tabs in code, trailing spaces, a missing final newline |

A single line may opt out with a comment naming the rule and a reason, which the reviewer then judges:

```
const char* path = std::getenv("SIM_TRACE"); // guard: allow determinism (selects a log file, never read by a step)
```

When you add a rule, add a selftest for it in `tools/guards/test_check.py` that fails without the rule.

## Code style

- C++20 in `sim/` and `hosts/`; C in `sim/include/sim/`. Four-space indent, braces on their own line, `camelCase` functions, `m_` members, `kConstants`. Match the file you are in.
- Public C functions accept a null world and do nothing. They validate every argument and document what they return on failure.
- Comments say why, or what a reader cannot see from the code. Units go next to every physical quantity.
- Warnings are errors in CI (`SIM_WARNINGS_AS_ERRORS=ON`). Build with it locally before you push.

## Pull requests

- One change per pull request. A rename, a refactor and a feature are three.
- The description follows the template: **What** the change does, **Why** (what was wrong or missing), and **How to verify** it, as commands a reviewer can run and what they should see. A reviewer should not need anything outside the repository to follow it.
- A change to what the room shows or does includes pictures in the description: before and after stills, and a short GIF when something moves or toggles. Record them with the scripted capture (`hosts/godot/tools/capture.gd` for stills, `movie.gd` for a shot), so a rerun gives the same frames, and strip their metadata with `tools/media/`. Attach them to the pull request description itself (drag them into GitHub's editor); they are never committed, to the pull request's branch or any other. Put the shot file in `hosts/godot/look/shots/` so a reviewer can record them again. If the change alters what the README's GIF shows, re-record `showcase/room.gif` on the `media` branch too.
- Commit messages: a short imperative subject (`heat: conduct into objects`), then a body if the why is not obvious.
- No generated-by or co-authored-by lines for tools.

## Dependencies

Each dependency is pinned in `cmake/Versions.cmake` by version, commit and SHA-256, and checked after download. Adding one needs a reason in the pull request that the existing ones cannot meet, and a license compatible with MIT. Only the system that needs a library links it (`LINK` in its `system.cmake`), so the guards can keep it out of everything else.
