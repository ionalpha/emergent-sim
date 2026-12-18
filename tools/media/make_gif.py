#!/usr/bin/env python3
"""Turns the frames Godot's Movie Maker wrote (hosts/godot/tools/movie.gd) into a GIF.

    python -I tools/media/make_gif.py <frames dir> <output.gif> [--skip N] [--source-fps N]

The first N frames of the movie are dropped (the global illumination is still settling) and the
rest is scaled to 640 px wide at 10 fps with a generated palette. All metadata is removed, so the
file carries no timestamp or timezone. Needs ffmpeg on PATH. Fails if the result is 8 MB or more.
tools/media/record_shot.py passes --skip and --source-fps from the shot file.
"""
import glob
import os
import shutil
import subprocess
import sys

WARMUP = 60        # frames dropped when --skip is not given
SOURCE_FPS = 30    # the --fixed-fps the movie was recorded at, when --source-fps is not given
GIF_FPS = 10
WIDTH = 640
COLORS = 96        # a smaller palette keeps the textured room under the size limit
LIMIT_BYTES = 8 * 1024 * 1024


def main(argv):
    args = argv[1:]
    warmup, source_fps = WARMUP, SOURCE_FPS
    try:
        while "--skip" in args:
            i = args.index("--skip")
            warmup = int(args[i + 1])
            del args[i:i + 2]
        while "--source-fps" in args:
            i = args.index("--source-fps")
            source_fps = int(args[i + 1])
            del args[i:i + 2]
    except (IndexError, ValueError):
        print(__doc__)
        return 2
    if len(args) != 2 or warmup < 0 or source_fps <= 0:
        print(__doc__)
        return 2
    frames, out = args
    count = len(glob.glob(os.path.join(frames, "frame*.png")))
    if count <= warmup:
        print(f"error: {count} frames in {frames}, need more than {warmup}")
        return 1
    if shutil.which("ffmpeg") is None:
        print("error: ffmpeg is not on PATH")
        return 1
    # Movie Maker numbers its files from 0: frame00000000.png
    pattern = os.path.join(frames, "frame%08d.png")
    chain = f"fps={GIF_FPS},scale={WIDTH}:-1:flags=lanczos"
    graph = (f"[0:v]{chain},split[a][b];[a]palettegen=max_colors={COLORS}:stats_mode=diff[p];"
             "[b][p]paletteuse=dither=bayer:bayer_scale=5:diff_mode=rectangle")
    cmd = [
        "ffmpeg", "-y", "-hide_banner", "-loglevel", "error",
        "-framerate", str(source_fps), "-start_number", str(warmup), "-i", pattern,
        "-filter_complex", graph,
        "-map_metadata", "-1", "-fflags", "+bitexact", "-flags:v", "+bitexact", "-loop", "0", out,
    ]
    subprocess.run(cmd, check=True)
    size = os.path.getsize(out)
    print(f"{out}: {size / 1048576:.2f} MB")
    if size >= LIMIT_BYTES:
        print("error: the GIF is 8 MB or more")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
