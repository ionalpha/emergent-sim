#!/usr/bin/env python3
"""Records a shot file (hosts/godot/look/shots/*.json) and writes the GIF.

    python -I tools/media/record_shot.py [shot.json] [--out showcase.gif] [--stills DIR]
                                         [--verify] [--godot PATH] [--resolution 1280x720] [--no-plume]
    python -I tools/media/record_shot.py [shot.json] --hash-only [--godot PATH]
    python -I tools/media/record_shot.py [shot.json] --plume-compare [--godot PATH]

Default: plays the shot in Godot's Movie Maker at the fps the shot names (this needs a rendering
window, so it opens one), then calls make_gif.py. The shot's end state hash is printed. Frames go to
a temporary directory that is deleted afterwards.

--stills DIR   also writes the stills the shot lists ("stills": [{"name", "step"}]) to DIR, with
               their metadata removed.
--verify       records twice and fails if the two end hashes differ.
--hash-only    plays the shot twice with --headless, writes no pictures and fails if the two end
               hashes differ. Needs no window; this is the check to run where nothing can be drawn.

--no-plume     leaves the host's steam out of the picture. The end hash must not change.
--plume-compare plays the shot headless with and without the steam and fails if the hashes differ.

A shot may list "gif_windows": [{"from": step, "to": step}]: only frames inside them go into the GIF,
so a long compressed shot (see "segments" in look/README.md) stays under the size limit. Stills are
taken from the first frame at or after the step they name, found from the frame lines movie.gd prints.

The Godot console executable comes from --godot, else $GODOT, else .deps/godot-*/ in the repository.
Needs ffmpeg on PATH for the GIF.
"""
import glob
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
PROJECT = os.path.join(ROOT, "hosts", "godot")
DEFAULT_SHOT = os.path.join(PROJECT, "look", "shots", "showcase.json")
HASH_LINE = re.compile(r"^shot (\S+) steps (\d+) frames (\d+) hash ([0-9a-f]+)\s*$", re.M)
FRAME_LINE = re.compile(r"^f (\d+) (\d+)\s*$", re.M)


def physics_hz():
    """The simulation's steps per second: the project's physics tick rate (60 when unset)."""
    with open(os.path.join(PROJECT, "project.godot"), encoding="utf-8") as f:
        found = re.search(r"^common/physics_ticks_per_second=(\d+)", f.read(), re.M)
    return int(found.group(1)) if found else 60


def find_godot(given):
    for candidate in (given, os.environ.get("GODOT")):
        if candidate:
            return candidate
    names = ("Godot_v*_win64_console.exe", "Godot_v*_linux.x86_64")
    for name in names:
        hits = sorted(glob.glob(os.path.join(ROOT, ".deps", "godot-*", name)))
        if hits:
            return hits[-1]
    return None


def play(godot, shot_path, frames_dir, resolution, extra=()):
    """Runs the shot once. Returns (hash, steps, frames, {frame index: step}). frames_dir None means headless."""
    shot_arg = "res://" + os.path.relpath(shot_path, PROJECT).replace(os.sep, "/")
    with open(shot_path, encoding="utf-8") as f:
        fps = int(json.load(f)["fps"])
    cmd = [godot, "--path", PROJECT]
    if frames_dir is None:
        cmd += ["--headless", "--fixed-fps", str(fps)]
    else:
        cmd += ["--resolution", resolution, "--write-movie", os.path.join(frames_dir, "frame.png"),
                "--fixed-fps", str(fps)]
    cmd += ["-s", "res://tools/movie.gd", "--", shot_arg, *extra]
    done = subprocess.run(cmd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    found = HASH_LINE.search(done.stdout)
    if done.returncode != 0 or not found:
        sys.stderr.write(done.stdout[-2000:] + done.stderr[-2000:])
        raise RuntimeError(f"Godot did not finish the shot (exit {done.returncode})")
    steps_of = {int(a): int(b) for a, b in FRAME_LINE.findall(done.stdout)}
    return found.group(4), int(found.group(2)), int(found.group(3)), steps_of


def main(argv):
    args = argv[1:]
    opts = {"--out": None, "--stills": None, "--godot": None, "--resolution": "1280x720"}
    flags = {"--verify": False, "--hash-only": False, "--no-plume": False, "--plume-compare": False}
    positional = []
    i = 0
    while i < len(args):
        a = args[i]
        if a in opts and i + 1 < len(args):
            opts[a] = args[i + 1]
            i += 2
        elif a in flags:
            flags[a] = True
            i += 1
        elif a.startswith("--"):
            print(__doc__)
            return 2
        else:
            positional.append(a)
            i += 1
    if len(positional) > 1:
        print(__doc__)
        return 2
    shot_path = os.path.abspath(positional[0]) if positional else DEFAULT_SHOT
    with open(shot_path, encoding="utf-8") as f:
        shot = json.load(f)
    godot = find_godot(opts["--godot"])
    if godot is None or not os.path.exists(godot):
        print("error: no Godot executable; pass --godot, set GODOT or run cmake -P tools/bootstrap.cmake")
        return 1

    extra = ["--no-plume"] if flags["--no-plume"] else []
    if flags["--plume-compare"]:
        with_plume = play(godot, shot_path, None, "")[0]
        without = play(godot, shot_path, None, "", ["--no-plume"])[0]
        print(f"{shot['name']}: hash {with_plume} with the plume, {without} without")
        if with_plume != without:
            print("error: the steam changed the simulation")
            return 1
        return 0

    if flags["--hash-only"]:
        first, steps, _, _ = play(godot, shot_path, None, "", extra)
        second, _, _, _ = play(godot, shot_path, None, "", extra)
        print(f"{shot['name']}: {steps} steps, hash {first} then {second}")
        if first != second:
            print("error: the two runs ended in different states")
            return 1
        return 0

    out = opts["--out"] or os.path.join(os.getcwd(), shot["name"] + ".gif")
    hz = physics_hz()
    fps = int(shot["fps"])
    skip = math.ceil(int(shot["warmup_steps"]) * fps / hz)
    hashes = []
    for run in range(2 if flags["--verify"] else 1):
        frames = tempfile.mkdtemp(prefix="shot_frames_")
        try:
            digest, steps, count, steps_of = play(godot, shot_path, frames, opts["--resolution"], extra)
            hashes.append(digest)
            print(f"recording {run + 1}: {steps} steps, {count} frames, hash {digest}")
            if run == 0:
                gif_frames, gif_skip = frames, skip
                windows = shot.get("gif_windows")
                if windows:
                    gif_frames = tempfile.mkdtemp(prefix="shot_gif_")
                    chosen = [i for i in sorted(steps_of)
                              if any(int(w["from"]) <= steps_of[i] < int(w["to"]) for w in windows)]
                    for n, i in enumerate(chosen):
                        shutil.copyfile(os.path.join(frames, "frame%08d.png" % i),
                                        os.path.join(gif_frames, "frame%08d.png" % n))
                    gif_skip = 0
                    print(f"gif: {len(chosen)} of {count} frames in {len(windows)} windows")
                made = subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "media", "make_gif.py"),
                                       gif_frames, out, "--skip", str(gif_skip), "--source-fps", str(fps)])
                if gif_frames != frames:
                    shutil.rmtree(gif_frames, ignore_errors=True)
                if made.returncode != 0:
                    return made.returncode
                if opts["--stills"]:
                    os.makedirs(opts["--stills"], exist_ok=True)
                    written = []
                    for still in shot.get("stills", []):
                        if steps_of:
                            index = min(i for i in steps_of if steps_of[i] >= int(still["step"]))
                        else:
                            index = round(int(still["step"]) * fps / hz)
                        source = os.path.join(frames, "frame%08d.png" % index)
                        target = os.path.join(opts["--stills"], still["name"] + ".png")
                        shutil.copyfile(source, target)
                        written.append(target)
                    if written:
                        subprocess.run([sys.executable, "-I", os.path.join(ROOT, "tools", "media", "strip_png.py")]
                                       + written, check=True)
        finally:
            shutil.rmtree(frames, ignore_errors=True)
    if len(set(hashes)) > 1:
        print("error: the recordings ended in different states: " + " ".join(hashes))
        return 1
    print(f"end state hash {hashes[0]}")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
