# Simulation

How much of the world can we simulate in one room?

There's a wet towel, a radiator and a cold window. Hang the towel over the radiator and it dries faster. A little later, the window fogs up. Wipe it with the towel and some of the water is back where it started.

We want to make a game where you can follow that water all the way around the room.

**Status:** Stage 1, building the first playable room. You can walk around the room, push the crates and watch heat spread from the radiator. Water, the towel's job and the window come next.

## What this is

An open-source experiment in simulation depth. Instead of a big world with shallow rules, we start with one small room and simulate it as thoroughly as we can. Every object has physical properties. Heat and water are amounts that move between the air and the things in the room, and we keep count of every drop.

The room is the start, not the limit. The simulation is built to run many rooms with the same code once one room is worth playing.

## The first room

A photograph is drying on the windowsill. Keep it dry while you dry the towel.

You can move things, turn the radiator up or down, open the window and wipe the glass. Opening the window lets damp air out. It also lets heat out. Moving the photograph might be the easiest solution. That counts.

Try the same room again with a warm pane of glass. If the towel dries and the window stays clear, where did the water go?

## Principles

- **Give things properties.** Cloth holds water. Warm, wet surfaces lose it to the air. Cold surfaces collect it. The window has no idea what a towel is.
- **Keep count.** Water and heat are never created or lost by accident. If water leaves through the window, we know how much. A towel you used on the glass is still damp when you pick it up again.
- **Show the cause.** A dark patch spreads across the towel. The glass clouds over. A bead runs down the pane. Pause at any moment and inspect what moved between objects.
- **Same input, same result.** The simulation is exactly repeatable on any machine. Record a session and anyone can replay it to the same outcome, which makes every surprise something we can study.
- **Play together.** Several people can share the room, each on their own machine. Every machine runs the whole simulation and they exchange only what each player does, so the room can get deeper without the network getting busier. [docs/multiplayer.md](docs/multiplayer.md) has the model.
- **Built to scale.** The world is a grid of chunks. One room is one chunk; more rooms are more chunks, and quiet chunks sleep. Depth in one room never means a rewrite later.
- **Earn the next object.** Before we add a second room, we want to see what people do with this one.

## How it's built

| Part | Choice | Why |
|---|---|---|
| Simulation kernels | [Slang](https://shader-slang.org/) | One source compiles to the GPU and to a CPU build. Both give bit-identical results. |
| Simulation library | C++20, with a plain C API | Runs headless and engine-free. Any language or engine that can call C can drive it. |
| Rigid bodies | [Jolt Physics](https://github.com/jrouwe/JoltPhysics) | Mature and fast, built in cross-platform deterministic mode and stepped inside the simulation library. |
| Engine | [Godot](https://godotengine.org/) 4.8 | Open source (MIT). Renders the room, handles input and audio. It is the first host; the simulation does not depend on it. |
| Godot binding | GDExtension via [godot-cpp](https://github.com/godotengine/godot-cpp) | The official C++ binding. |
| Scripting | Open (Lua or GDScript) | Scripts send the same inputs a player does and never write simulation state, so every session stays replayable. |

Simulation state is integer fixed-point, so results match across CPUs and GPUs. Each step reads the previous state and writes the next, so nothing depends on the order work runs in.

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

Engines are hosts. A host turns input devices into simulation inputs, draws the objects the simulation reports, and can lend it a GPU through the small interface in `sim/compute.h`. Godot is the first; another engine would add a directory under `hosts/` and leave `sim/` untouched. The headless host proves this in every full CI build, which also checks that Windows and Linux end on the same state hash.

A camera is not part of the simulation. First person, third person and ghost are views in the host, and a ghost sends no inputs, so watching can never change what happens.

## Build and run

Needs CMake 3.28+, Git, Python 3.8+, and Visual Studio 2022 on Windows or a C++20 compiler and Ninja on Linux.

```
cmake -P tools/bootstrap.cmake      # downloads the pinned Godot and Slang into .deps/
cmake --preset windows              # or: linux
cmake --build --preset windows      # the library, the tests, both hosts
ctest --preset windows              # simulation tests, guards, GPU parity, scripted runs of both hosts
.deps/godot-4.8-stable/Godot_v4.8-stable_win64.exe --path hosts/godot
```

**Controls:** WASD move, mouse look, Space jump, Shift sprint, F shake the room. V switches first and third person; G leaves your body as a ghost and comes back. Click captures the mouse, Esc releases it.

## Roadmap

### Stage 1: a playable room (current)

1. **Setup.** Repo layout, pinned dependencies, one command to build, run and test.
2. **Foundations.** The chunked grid, the step loop, and how objects exchange heat and water with the air.
3. **Standards.** [AGENTS.md](AGENTS.md) and [CONTRIBUTING.md](CONTRIBUTING.md): the rules every contribution meets.
4. **Tests.** Conservation checks, GPU and CPU parity, and recorded sessions replayed in CI.
5. **Tooling.** A headless runner, hot reload, and an in-game inspector for following quantities between objects.
6. **The room.** Towel, radiator, window and photograph, with every interaction above.
7. **Heat and moisture.** Diffusion, evaporation, condensation and absorption.
8. **Make it visible.** Wet cloth darkens, glass fogs, beads run, paper stains.
9. **Two players, one room.** A multiplayer proof of concept: inputs stamped by step and seat, snapshots for joining, hash checks between machines, then two players in the room over a real network.

### Stage 2: open the doors

Playable builds, issue templates, starter issues, and an invitation to break the model.

### Stage 3: go deeper

New materials, objects and effects, added one at a time once the room has shown what people use.

## Contributing

People and AI agents are both welcome. Every contribution, from either, meets the standards in [AGENTS.md](AGENTS.md) and ships with a test. Start with [CONTRIBUTING.md](CONTRIBUTING.md).

The most useful thing you can send us right now is an experiment. Tell us what you'd change in the room, what you'd expect to happen, and what would convince you the model got it wrong.

For example: wipe two identical panes with two identical towels, one dry and one already soaked. How much water should each towel pick up?

## License

MIT
