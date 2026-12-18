# How much of the world can we simulate in one room?

So far we’ve got four metres by three, six crates of questionable stability and a desk fan with just enough cord to get into trouble.

[Run the room](#build-and-run) · [Change the rules](#change-the-rules) · [Contribute](#contributing)

## A look around the room

### Shake the room

Press **F**. Try following the pan on the first shake and the crates on the next. Once everything hits the floor, look up. The pendant is still swinging.

<img src="https://github.com/user-attachments/assets/86ee46bb-1071-4feb-b1da-282b2175eb27" alt="Six crates lift off the floor as the pan leaves the hob and the pendant swings" width="100%">

### Bring the pan to a boil

Press **E** by the hob. The ring glows before the water gets hot. Look inside the rim for the first bubbles, then watch the steam rise. This clip skips the wait for the water to boil.

<img src="https://github.com/user-attachments/assets/438397f2-46a7-444a-a539-fa19eb6abf5f" alt="The hob glows under the round pan, bubbles break the surface and steam rises" width="100%">

### Follow the draft

The candle flame straightens as the fan turns away. The smoke above it keeps drifting. Press **R** near the fan to pull the plug and watch the blades coast to a stop.

<img src="https://github.com/user-attachments/assets/aa130995-1151-4bcd-bb23-961f8004f52a" alt="The fan sweeps past the candle, bending its flame and leaving a curved trail of smoke" width="100%">

Look for dust in the sunlight. Walk through a patch that’s settled on the floor, then turn around to see what you’ve stirred up. Press **H** by the radiator to see how heat spreads through the room.

### Watch the blinds swing

That same **F** key gives the five wooden slats a shove. Watch the gaps between them and the strips of sunlight they let through as they swing on their cords.

<img src="https://github.com/user-attachments/assets/800c71de-9c39-439a-a7c2-c996df9638ba" alt="Wooden slats swing on their cords and shift the sunlight through the window" width="100%">

### Tug the net curtain

Run the `net` scene and aim through a gap in the blinds. Hold the **left mouse button** over the embroidered hem and drag. The cloth stretches around the spot you grabbed. Let go and watch the folds settle.

<img src="https://github.com/user-attachments/assets/f0177fb9-9b50-4c4e-b030-8d45db70cf6b" alt="The embroidered net curtain stretches at the point of a pull and settles after release" width="100%">

### Open the aquarium tap

The tank holds 24 litres of water and, so far, no fish. Stand by the pine cabinet and press **L**. Follow the stream down past the cabinet doors. Leave the tap open and the flow slows as the water level drops.

<img src="https://github.com/user-attachments/assets/114a04a8-b9aa-4005-86a4-f0eed4a3f21f" alt="Water runs from the aquarium outlet past the cabinet doors to the floor" width="100%">

### Watch the floorboards get wet

Here’s the leak from floor level. Watch the rings where the stream lands and the reflection spreading towards the crate. Press **L** again to close the tap, or put the pan under the stream and see how long it takes to overflow.

<img src="https://github.com/user-attachments/assets/aec9ed70-dddd-4fb1-8896-a6b99245396f" alt="Ripples form under the stream as a reflective patch spreads across the floorboards" width="100%">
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

Try `--play --scene net` after the separator to see a short ivory curtain between the glass and the five wooden slats. Stand near the window and aim through a gap at the embroidered hem. Hold left mouse and move your hand to pull one spot, then release to let it settle. The original `room` scene keeps just the blinds.

The same choice is the `scene_id` property of the `SimRoom` node (default `room`); `-- --scene` overrides it. The headless host takes the same id: `sim_headless --steps 600 --scene <id>`, with `--content DIR` to read another content folder.

Click to capture the mouse and press Esc to release it. Use WASD to move, the mouse to look, Space to jump and Shift to sprint. Press V to switch between first and third person, G to leave your body and return, or F to shake the room. H shows or hides the heat overlay (hidden at start), and F2 hides the HUD for a clean picture.

Aim at a nearby crate or the pan and **hold left mouse** to pick it up. Look around to move it. **Release left** to drop it. While holding left, **tap right** to toss it or **hold right** for up to one second and release right to throw harder. Releasing left first cancels the throw and drops the prop.

### Try the window and towel

In Godot, open `main.tscn`, select **Room** and set **Scene Path** to `res://content/water_room/bundle.json`. Run the scene, walk up to the window and press **X** to wipe the glass. Watch how quickly it starts to fog up again. Press **F1** to follow the water from the glass into the towel. Clear **Scene Path** to return to the main room.

### Run the wipe experiment without graphics

```sh
build/windows/hosts/headless/Release/sim_headless --experiment experiments/wipe.json --scene content/scenes/water_room/bundle.json
```

On Linux use `build/linux/hosts/headless/sim_headless` with the same arguments. The output reports water in milligrams. Look for `water_mg` and the result of each [experiment check](docs/experiments.md).

## Under the hood

Godot draws the room. The [C++ simulation](sim/) runs on its own, so the [wipe experiment](experiments/wipe.json) uses the same rules as the game. Replay the same inputs and you’ll get the same result.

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

1. **A playable room (now).** Toss a crate, boil the pan dry, stir up dust with the fan or let the aquarium drain.
2. **Open to contributors.** Issue templates, starter issues and playable builds on GitHub releases.
3. **Deepen.** New materials, objects and phenomena, one at a time, guided by what people do with the room.

## Contributing

What does the room get wrong? Tell us what you tried, what happened and what you expected. If you can turn it into a small experiment someone else can run, even better.

For code changes, start with [Contributing](CONTRIBUTING.md) and the [project standards](AGENTS.md). Include a test that shows the difference your change makes.

[MIT license](LICENSE)
