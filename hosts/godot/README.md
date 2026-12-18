# Godot host

A Godot 4.8 project and the GDExtension (`extension/`) that adapts the simulation's C API to it.
`look/README.md` describes how the room is drawn.

## Recording the showcase shot

The shot is `look/shots/showcase.json`: a camera path and timed inputs, all keyed by simulation
step. One command plays it with Godot's Movie Maker and writes the GIF:

```
python -I tools/media/record_shot.py --out showcase.gif --stills pictures
```

It needs the extension built (`cmake --build --preset windows`), the Godot console executable from
`cmake -P tools/bootstrap.cmake` (or `--godot PATH`, or `$GODOT`) and ffmpeg on PATH. Recording
renders frames, so it opens a Godot window for the length of the shot (about 15 s). The command
prints the shot's end state hash, writes a GIF under 8 MB at 800 px wide with no metadata, and with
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
