How much of reality can we simulate in one room? This is an open-source experiment to find out. We simulate what happens in the room as deeply as we can, down to the scale a person standing in it could see, feel or measure.

There's a wet towel, a radiator and a cold window. Hang the towel over the radiator and it dries faster. A little later, the window fogs up. Wipe it with the towel and some of the water is back where it started. We want to follow that water all the way around the room.

That chain is the standard every object in the room is held to. Which objects the room holds, and how big it is, are still open.

**Status:** early. Today's room is 4 m by 3 m with a 2.5 m ceiling, with crates and a radiator. You can walk around it, push the crates and watch heat spread from the radiator. The room scene includes a moisture model and a cold pane.

## One room, simulated as deeply as we can

Most simulations cover a big world with shallow rules. We start with one small room and go as deep as the room allows. Every object has physical properties. Heat and water are amounts that move between the air and the things in the room, and we keep count of every drop.

You can walk around inside the room in first person, which is the quickest way to try an idea: put the towel somewhere and watch what happens to it.

The room is the start. The same code is meant to run many rooms once one room is right.

## Where we stop: at what a person could notice

Reality goes all the way down, so we draw a line. We simulate what a person in the room could see, feel or measure with ordinary instruments. Below that scale, a material's measured properties stand in for the mechanism.

- **Air** is a grid of 25 cm cells, each with its own temperature, and humidity next. Air molecules are never simulated.
- **Water** is always held by something: a drinking glass or a kettle, a puddle on the floor, a towel, a film on the window, or the air in one 25 cm cell. We track where every gram goes. Pour it, spill it or, later, break the glass it is in, and it ends up somewhere you can find it. Drops appear where you could see them, as a bead running down the window.
- **Materials** carry numbers: how well they conduct heat, how much water they hold and how fast they give it up. A towel's fibres are a number for its absorbency.
- **Solid objects** are rigid bodies with mass, friction and a material.
- **Nothing atomic.** No chemistry, no molecules, no quantum effects.

A rule belongs in the simulation if changing it would change something a person in the room could notice. Anything finer is a number in a material file.

## See something we don't simulate? Add it

If something in the room would behave differently in a real one, the simulation is missing a piece. A mug that never cools, a curtain the draught never moves, a floor that stays dry under a dripping towel: each one is a pull request waiting to be written.

The pull request adds what is missing (a material value, a rule, an object) with a test that shows it behaving as it would in a real room. The line in the section above decides whether it belongs: if a person in the room could notice the difference, it does.

## Principles

- **Give things properties.** Cloth holds water. Warm, wet surfaces lose it to the air. Cold surfaces collect it. The window has no idea what a towel is.
- **Keep count.** Water and heat are never created or lost by accident. If water leaves through the window, we know how much. A towel you used on the glass is still damp when you pick it up again.
- **Show the cause.** A dark patch spreads across the towel. The glass clouds over. A bead runs down the pane. Pause at any moment and inspect what moved between objects.
- **Same input, same result.** The simulation is exactly repeatable on any machine. Record a session and anyone can replay it to the same outcome, so every surprise can be studied.
- **Shared rooms.** Several people can be in the room at once, each on their own machine. Every machine runs the whole simulation and they exchange only what each person does, so the network carries the same few bytes however deep the room gets. [docs/multiplayer.md](docs/multiplayer.md) has the model.
- **Built to grow.** The world will be a grid of chunks: one room is one chunk, more rooms are more chunks, and chunks where nothing is happening sleep. Going deeper in one room should never force a rewrite later.
- **Tune it without code.** Every number someone might want to change, from a towel's absorbency to walking speed, is data in `content/`. Code holds only what keeps the simulation exact and repeatable.
- **Anyone can add what's missing.** The room grows by people spotting what it gets wrong and fixing it, one object or rule at a time.
- **One room before two.** Before we add a second room, we want to see what people do with this one.

## How it's built

| Part | Choice | Why |
|---|---|---|
| Simulation kernels | [Slang](https://shader-slang.org/) | One source compiles to the GPU and to a CPU build. Both give bit-identical results. |
| Simulation library | C++20, with a plain C API | Runs headless and engine-free. Any language or engine that can call C can drive it. |
| Rigid bodies | [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | Mature and fast, built in cross-platform deterministic mode and stepped inside the simulation library. |
| Engine | [Godot](https://godotengine.org/) 4.8 | Open source (MIT). Draws the room and handles input and audio. It is the first host; the simulation does not depend on it. |
| Godot binding | GDExtension via [godot-cpp](https://github.com/godotengine/godot-cpp) | The official C++ binding. |
| Scripting | Open (Lua or GDScript) | Scripts send the same inputs a person does and never write simulation state, so every session stays replayable. |

Heat is integer fixed point, so its CPU and GPU kernels give the same bytes. Each heat step reads the previous grid and writes the next, so the order GPU threads run in changes nothing. Rigid bodies use Jolt's cross-platform deterministic mode, and CI checks that Windows and Linux end on the same state hash.

### Layout

```
sim/                  the simulation library: no engine code
  include/sim/        the whole public C API: sim.h (the world), compute.h (GPU),
                      and one header per system (heat.h, rigid_bodies.h, characters.h)
  core/               maths, hashing, grid indexing; no simulation meaning
  world/              what every system shares: object table, inputs, pushes,
                      collision queries, step order, state hash
  systems/<name>/     one aspect of the simulation each, with a README and tests:
                      heat, rigid_bodies, characters
hosts/                programs that run the simulation
  godot/              the Godot project and the GDExtension that drives the C API
  headless/           a console program with no engine at all
tests/                tests of the world as a whole
cmake/, tools/        build helpers, pinned versions, toolchain download, guards
docs/                 design documents, starting with multiplayer.md
```

Systems never include each other. They share through `world/`: rigid_bodies writes crate poses into the object table and answers raycasts; characters asks those raycasts where the walls are and never touches the physics library. Adding a system is adding a directory with a `system.cmake`; nothing else lists them.

Engines are hosts. A host turns input devices into simulation inputs, draws the objects the simulation reports, and can lend it a GPU through the small interface in `sim/compute.h`. Godot is the first; another engine would add a directory under `hosts/` and leave `sim/` untouched. The headless host proves this in every full CI build.

A camera is outside the simulation. First person, third person and ghost are views in the host, and a ghost sends no inputs, so watching can never change what happens.

## Build and run

Needs CMake 3.28+, Git, Python 3.8+, and Visual Studio 2022 on Windows or a C++20 compiler and Ninja on Linux.

```
cmake -P tools/bootstrap.cmake      # downloads the pinned Godot and Slang into .deps/
cmake --preset windows              # or: linux
cmake --build --preset windows      # the library, the tests, both hosts
ctest --preset windows              # simulation tests, guards, GPU parity, scripted runs of both hosts
.deps/godot-4.8-stable/Godot_v4.8-stable_win64.exe --path hosts/godot
```

**Controls:** WASD move, mouse look, Space jump, Shift sprint, F shake the room, X wipe nearby glass with a nearby cloth, F1 toggle the transfer inspector. V switches first and third person; G leaves your body as a ghost and comes back. Click captures the mouse, Esc releases it.

## Run an experiment

From the repository root after building on Windows, run

```
build/windows/hosts/headless/Release/sim_headless --experiment experiments/room.json --scene content/scenes/room/scene.json
```

See [experiments and replay](docs/experiments.md) for the file format. For a new rule, check the [system contracts](docs/contracts.md) before choosing its phase.

Run `ctest --preset windows -R world.costs -V` to compare 1,920 and 15,360 cells. Each row gives total microseconds for 120 simulation steps and 120 separate whole-world hashes on the resulting state. Field bytes count one CPU heat field. Timings vary by machine and stay out of replay hashes.

## Investigate a difference

Use `sim_world_clone(world)` to take an independent in-memory copy at a step boundary. It includes pending inputs. Step both worlds with the same actions and compare `sim_world_state_hash` after each step. At the first difference, enumerate `sim_world_system_name` from index zero until it returns null and compare `sim_world_system_hash` for each name. If all private hashes match, check the shared object table and input queues. Free both worlds with `sim_world_destroy`.

## Roadmap

### Stage 1: the first room (current)

1. **Setup.** Repo layout, pinned dependencies, one command to build, run and test.
2. **Foundations.** The chunked grid, the step loop, and how objects exchange heat and water with the air.
3. **Standards.** [AGENTS.md](AGENTS.md) and [CONTRIBUTING.md](CONTRIBUTING.md): the rules every contribution meets.
4. **Tests.** Conservation checks, GPU and CPU parity, and recorded sessions replayed in CI.
5. **Tooling.** A headless runner, hot reload, and an inspector for following quantities between objects.
6. **The room.** What it holds is still open. The first objects are the ones that move heat and water around it, each with every interaction it has with the rest.
7. **Heat and moisture.** Diffusion, evaporation, condensation and absorption.
8. **Make it visible.** Wet cloth darkens, glass fogs, beads run, paper stains.
9. **Two people, one room.** A multiplayer proof of concept: inputs stamped by step and seat, snapshots for joining, hash checks between machines, then two people in the room over a real network.

### Stage 2: open the doors

Downloadable builds, issue templates, starter issues, and an invitation to break the model.

### Stage 3: go deeper

New materials, objects and effects, added one at a time once the room has shown what people use.

## Contributing

People and AI agents are both welcome. Every contribution, from either, meets the standards in [AGENTS.md](AGENTS.md) and comes with a test. Start with [CONTRIBUTING.md](CONTRIBUTING.md).

The most useful thing you can send us is something the room gets wrong. Fix it in a pull request, or describe it as an experiment: what you'd change in the room, what you'd expect to happen, and what would convince you the model got it wrong.

For example: wipe two identical panes with two identical towels, one dry and one already soaked. How much water should each towel pick up?

## License

[MIT](LICENSE)
