![The room as it runs today: a pan steams on the hob, then a shake bounces the crates and swings the ceiling lamp](https://media.githubusercontent.com/media/ionalpha/emergent-sim/media/showcase/room.gif)

An interactive simulation that keeps getting deeper, starting with one cosy room. Submit a pull request to expand it.

The room is four metres by three, with a ceiling 2.5 metres high, and even that much space is full of things to simulate. Heat spreads from the radiator into the air. A pan of water comes to the boil and its steam rises into the room. Water condenses on cold glass and soaks into whatever touches it. Crates topple when the room shakes, and the lamp swings on its chain. Each of these changes the others.

The simulation runs them together, by rules you can read and change. It is a headless C++ library with [Jolt](https://github.com/jrouwe/JoltPhysics) for rigid bodies, and Godot draws it. The same inputs always end in the same state on any machine, so several players can share one room and any run can be replayed exactly. The rules are the same in every place, so whatever the room gets right carries over to the next place. Each pull request adds a material, an object, a phenomenon or a place, and the room gets a little closer to the real thing.

## What you can try today

Aim at a nearby crate or the pan and **hold left mouse** to pick it up. Look around to move it. **Release left** to drop it. While holding left, **tap right** to toss it or **hold right** for up to one second and release right to throw harder. Releasing left first cancels the throw and drops the prop.

In the default room you can walk around and shove the crates. Press **E** to switch on the hob and watch the pan boil, **F** to shake the room and set the lamp swinging, **R** near the counter to pull the desk fan's plug from the wall (and again to plug it back in), and **H** to see heat spreading from the radiator. Knock the fan off the counter and its cord yanks the plug out.

Find the glass aquarium on the pine cabinet between the radiator and the kitchen counter. Stand close and press **L** to open the outlet. Watch the stream narrow as the water level falls, then press **L** again to close it. The gauge shows temperature, dissolved oxygen and pressure at the bottom of the tank.

To try the water experiment after building, open `main.tscn` in Godot, select **Room** and set **Scene Path** to `res://content/water_room/bundle.json`. Run the scene. Get close to the window, press **X** to wipe the pane with the towel, then open the transfer inspector with **F1** to see where the water goes.

## Where did the water go?

Water and heat are amounts that move between places; the simulation never creates or deletes them. The [wipe experiment](experiments/wipe.json) starts with 30 grams of water on the window, and a little more condenses before the wipe.

One step later there’s already water on the glass again.

| Where the water is | At the start | After three steps |
| --- | ---: | ---: |
| Air | 144 g | 143.98 g |
| Window | 30 g | 0.04 g |
| Towel | 0 g | 29.98 g |
| **Total** | **174 g** | **174 g** |

The room is closed, so the total should stay the same. We check that, then replay the experiment to make sure we get the same result.

## Change the rules

The laws are code: heat spreads to neighbouring air, water moves between air, cloth and glass, bodies collide. The numbers those laws use are data in [`content/`](content/README.md): gravity, the starting temperature, how fast heat spreads, what each material weighs and how much water it holds. A few numbers are still in code, and we're moving them out.

So a new place is a folder of data. A log cabin on a winter night, a lab, a cave where crystals give off heat: each is a scene file, its props and their materials. The rules stay the same everywhere, so what you learn about heat and water in one place still works in the next. The default room aims to match the real world. A scene that changes a value says so in its own file, and that value is checked when the scene loads.

## Build and run

You’ll need Git, CMake 3.28+ and Python 3.8+. On Windows use Visual Studio 2022. On Linux use Ninja and a C++20 compiler.

From the repository root, run the following commands. On Linux replace `windows` with `linux`. The first command downloads the pinned versions of Godot and Slang and installs the Git pre-push hook.

```sh
cmake -P tools/bootstrap.cmake
cmake --preset windows
cmake --build --preset windows
ctest --preset windows
```

Open `hosts/godot` in Godot 4.8 or launch the room directly on Windows.

```sh
.deps/godot-4.8-stable/Godot_v4.8-stable_win64.exe --path hosts/godot -- --play
```

`--play` brings the window to the front. Without it, as in the tests and scripted runs, the window opens off screen and never takes focus, so automated runs don't interrupt whoever is at the machine. Running from the Godot editor counts as play.

The room is the scene `room` (`content/scenes/room/scene.json`). To start any other scene in `content/scenes/`, give its id. A scene needs nothing else: its props, lights and heaters come from content files.

```sh
.deps/godot-4.8-stable/Godot_v4.8-stable_win64.exe --path hosts/godot -- --play --scene <id>
```

The same choice is the `scene_id` property of the `SimRoom` node (default `room`); `-- --scene` overrides it. The headless host takes the same id: `sim_headless --steps 600 --scene <id>`, with `--content DIR` to read another content folder.

Click to capture the mouse and press Esc to release it. Use WASD to move, the mouse to look, Space to jump and Shift to sprint. Press V to switch between first and third person, G to leave your body and return, or F to shake the room. H shows or hides the heat overlay (hidden at start), and F2 hides the HUD for a clean picture.

### Run the wipe experiment without graphics

```sh
build/windows/hosts/headless/Release/sim_headless --experiment experiments/wipe.json --scene content/scenes/water_room/bundle.json
```

On Linux use `build/linux/hosts/headless/sim_headless` with the same arguments. The output reports water in milligrams. Look for `water_mg` and the result of each [experiment check](docs/experiments.md).

## Under the hood

Godot draws the room. The [C++ simulation](sim/) runs on its own, so the command above uses the same rules as the game.

We divide the air into 25 cm cubes. The heat calculation uses fixed-point arithmetic so we can run the same Slang code on the CPU and GPU and compare the results byte for byte. [Jolt](https://github.com/jrouwe/JoltPhysics) handles rigid bodies.

See the [developer guide](docs/development.md) for a tour of the code and how to track down a replay that goes wrong.

## What’s next

**In the room.** Open the window and follow the draught from the radiator to the sill. One air field will move everything that air should move: a draught swings the blinds, and anything moving fast pushes the lamp with its wake. Spills run downhill, pool against a threshold and soak into what they reach. Paper and cloth wick water upwards. Mist forms where humid air cools and clears in a draught. Surfaces keep a record of what happened to them (wet, charred, sooted, worn), and the room shows that record without a HUD: cloth darkens as it gets wet and drops run down the pane. Later you will be able to hear the difference between a splash and a drip.

**More places, same rules.** Each new place is a folder of data:

- a log cabin with a wood stove, a rain-wet porch and a draughty window;
- a lab with a burner, glassware, a fume hood and a fridge that cycles;
- a cave with dripping water, warm crystals and a cauldron, its odd rules set in its own data;
- a museum of exhibit rooms, each one showing off and testing one simulation;
- rooms generated from a seed, identical on every machine that uses the same seed.

**Proof that it behaves like the world.** We'll check results against published measurements, run every seed through the same checks, replay recordings across platforms and compare the CPU and GPU builds byte for byte. Frame-time baselines will catch slowdowns.

**Together.** Several people in one room, each on their own machine. Every machine runs the whole simulation, and they send each other only what each player did. Eventually two people will be able to argue over who left the window open. [Networked multiplayer](docs/multiplayer.md) is designed but doesn't run yet.

### Stages

1. **A playable room (now).** Move things, change the radiator, open the window, wipe the glass, and watch water and heat behave, with tests that prove nothing is lost and every run replays.
2. **Open to contributors.** Issue templates, starter issues and playable builds on GitHub releases.
3. **Deepen.** New materials, objects and phenomena, one at a time, guided by what people do with the room.

## Contributing

What does the room get wrong? Tell us what you tried, what happened and what you expected. If you can turn it into a small experiment someone else can run, even better.

For code changes, start with [Contributing](CONTRIBUTING.md) and the [project standards](AGENTS.md). Include a test that shows the difference your change makes.

[MIT license](LICENSE)
