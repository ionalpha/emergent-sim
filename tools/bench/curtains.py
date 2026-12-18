"""Run from the repo root after a Windows build. Optional --godot EXE measures the window view."""
import argparse
import json
from pathlib import Path
import shutil
import statistics
import subprocess
import tempfile


def frame_times(exe, project):
    shot = project / "look/shots/curtain.json"
    data = json.loads(shot.read_text(encoding="utf8"))
    data.update(inputs=[], profile_steps=[60, 300], end_step=302)
    shot.write_text(json.dumps(data), encoding="utf8")
    result = subprocess.run([exe, "--path", project, "--resolution", "1280x720", "--disable-vsync",
                             "--fixed-fps", "30", "-s", "res://tools/movie.gd", "--",
                             "res://look/shots/curtain.json"], capture_output=True, text=True,
                            timeout=120, check=True)
    samples = sorted(float(line.split()[2]) for line in result.stdout.splitlines()
                     if line.startswith("render_ms "))
    if len(samples) < 100 or samples[0] <= 0 or "ERROR:" in result.stderr or "shot curtain" not in result.stdout:
        raise RuntimeError(result.stderr + result.stdout[-500:])
    print("viewport GPU ms", len(samples), "frames p50", round(statistics.median(samples), 3),
          "p95", round(samples[int(len(samples) * 0.95)], 3), flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--godot", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp) / "content"
        shutil.copytree("content", root)
        project = Path(tmp) / "hosts/godot"
        if args.godot:
            shutil.copytree("hosts/godot", project)
        path = root / "scenes/net/scene.json"
        scene = json.loads(path.read_text(encoding="utf8"))
        net = scene["curtains"][0]
        # Superimpose sheets to isolate solver cost and stress transparent overdraw.
        for order in ((0, 1, 10), (10, 0, 1), (1, 10, 0)):
            for count in order:
                for name, panel in (("window", net), ("fan", dict(net, top=[3.22, 1.49, 0.44], width=0.48))):
                    scene["curtains"] = [panel] * count
                    path.write_text(json.dumps(scene), encoding="utf8")
                    print(name, count, end=" ", flush=True)
                    subprocess.run(["build/windows/tests/Release/sim_costs.exe", "curtains", root, str(count)],
                                   timeout=60, check=True)
                    if args.godot and name == "window":
                        frame_times(args.godot.resolve(), project)


if __name__ == "__main__":
    main()
