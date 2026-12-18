"""Time the whole headless room, including startup, at several dust budgets."""
import json
import platform
import shutil
import statistics
import subprocess
import tempfile
import time
from pathlib import Path

exe = Path("build/windows/hosts/headless/Release/sim_headless.exe").resolve()
print(platform.processor())
with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp) / "content"
    shutil.copytree("content", root)
    path = root / "props/counter/prop.json"
    prop = json.loads(path.read_text(encoding="utf8"))
    dust = prop["aspects"].pop("dust")
    for n in (0, 1000, 4096, 10000, 100000):
        if n:
            prop["aspects"]["dust"] = dict(dust, count=n)
        path.write_text(json.dumps(prop), encoding="utf8")
        times = []
        for _ in range(3):
            start = time.perf_counter()
            subprocess.run([exe, "--content", root, "--scene", "room", "--steps", "600"],
                           check=True, stdout=subprocess.DEVNULL)
            times.append((time.perf_counter() - start) * 1000 / 600)
        print(n, "particles", n * 25, "payload bytes", round(statistics.median(times), 4), "ms/step")
