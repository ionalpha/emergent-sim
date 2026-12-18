# Godot host

A Godot 4.8 project and the GDExtension (`extension/`) that adapts the simulation's C API to it.
`look/README.md` describes how the room is drawn.

## Spill rescue

After building, launch the tabletop experiment from the repository root.

```
.deps/godot-4.8-stable/Godot_v4.8-stable_win64.exe --path hosts/godot res://spill.tscn -- --play
```

Hold Space to tip the cup and release to lift it. Press T to place or lift the towel,
C to move a catch tray under the stream and R to start with fresh materials.
Try moving the tray halfway through a pour. Water held by lifted objects stays with them.

The [moisture system](../../sim/systems/moisture/README.md) drives the board.
This is a separate experiment with a fixed lip position, a one-tick stream and a
shallow sloping surface. The cloth has six connected bands. The photo darkens
according to its total uptake. The 12 g print limit and 320 g towel capacity are
experiment settings. They have yet to be calibrated against physical samples.

To record both 420-tick takes, run the following from the repository root with
a built extension and ffmpeg on PATH. Give the output file an absolute path.
Replace `<root>` with the repository path.

```
.deps/godot-4.8-stable/Godot_v4.8-stable_win64_console.exe --path hosts/godot --fixed-fps 30 --write-movie "<root>/build/spill.avi" res://spill.tscn -- --show-spill
ffmpeg -i build/spill.avi -an -c:v libx264 -crf 16 -pix_fmt yuv420p -movflags +faststart -map_metadata -1 build/spill-rescue.mp4
ctest --preset windows -R spill --output-on-failure
```

The replay check runs the same controls twice per setup, checks the 250,000 mg
balance each tick and compares final hashes. The C++ tests also clone the world
with a queued input and compare every subsequent step.

## Recording the showcase shot

The shot is `look/shots/showcase.json`: a camera path and timed inputs, all keyed by simulation
step. One command plays it with Godot's Movie Maker and writes the GIF:

```
python -I tools/media/record_shot.py --out showcase.gif --stills pictures
```

It needs the extension built (`cmake --build --preset windows`), the Godot console executable from
`cmake -P tools/bootstrap.cmake` (or `--godot PATH`, or `$GODOT`) and ffmpeg on PATH. Recording
renders frames, so it opens a Godot window for the length of the shot (about 40 s). The command
prints the shot's end state hash, writes a GIF under 8 MB at 640 px wide with no metadata, and with
`--stills` saves the pictures the shot lists. `--verify` records twice and fails if the two end
hashes differ.

To check determinism without a window:

```
python -I tools/media/record_shot.py --hash-only
```

plays the shot twice with `--headless`, prints both end hashes and fails if they differ. CTest runs
the same check as `godot.showcase_shot_hash`.

Another shot is another file in `look/shots/`: `record_shot.py path/to/shot.json`. The format is in
`look/README.md`.
