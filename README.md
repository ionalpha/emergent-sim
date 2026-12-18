# Reality Sim

**How much of reality can we simulate in one room?**

![The room as it runs today: daylight through the window, crates on the floor, and the heat overlay switched on and off](https://media.githubusercontent.com/media/ionalpha/reality-sim/media/showcase/room.gif)

Hang a wet towel over a radiator in winter. It dries, the air gets a little more humid and, if the window is cold enough, some of that water ends up on the glass. Wipe the window with the towel and you’ve got some of your water back.

We’d like to be able to follow that water all the way round. Then we want to crack the window open and see how much of it we lose.

Reality Sim is an open-source game experiment. For now we’ve given ourselves four metres by three and a ceiling 2.5 metres high. Even in a room that small, we keep finding things we’ve missed.

## What you can try today

In the default room you can walk around, shove the crates and watch heat spread from the radiator.

To try the water experiment after building, open `main.tscn` in Godot, select **Room** and set **Scene Path** to `res://content/water_room/bundle.json`. Run the scene. Get close to the glass and the towel, press **X** to wipe the pane, then open the transfer inspector with **F1** to see where the water goes.

The window has no idea what a towel is. Water collects on the cold glass. How much the cloth can pick up depends on how much it’s already holding.

## Where did the water go?

Our [wipe experiment](experiments/wipe.json) starts with 30 grams of water on the window. By the time you wipe it, another 0.02 grams have condensed. The towel picks up all 30.02 grams.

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

Click to capture the mouse and press Esc to release it. Use WASD to move, the mouse to look, Space to jump and Shift to sprint. Press V to switch between first and third person, G to leave your body and return, or F to shake the room. H shows or hides the heat overlay (hidden at start).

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

We want to see the cloth darken as it gets wet and watch drops run down the pane. Eventually we’d like two people to be able to argue over who left the window open. [Networked multiplayer](docs/multiplayer.md) is still in development.

## Contributing

What does the room get wrong? Tell us what you tried, what happened and what you expected. If you can turn it into a small experiment someone else can run, even better.

For code changes, start with [Contributing](CONTRIBUTING.md) and the [project standards](AGENTS.md). Include a test that shows the difference your change makes.

[MIT license](LICENSE)
