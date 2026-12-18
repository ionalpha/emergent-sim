#!/usr/bin/env python3
"""Oracle test: sim/core/humid_tables.hpp against PsychroLib.

    python -I tools/humid/test_humid_tables.py <path to humid_probe>

Parameters and limits (rel_tol, dew_tol_c) come from tools/humid/humid_tables.json. Checks:
  1. every table node is PsychroLib's value rounded to 16.16 (within half a unit);
  2. the real C++ lookups (via humid_probe), swept in 1/64 degree steps over the table range,
     stay within rel_tol of PsychroLib (relative), and dew points, fed PsychroLib's saturation
     pressures, return the temperature within dew_tol_c. The one segment holding PsychroLib's
     ice/water jump at 0.01 C is measured apart and held to 2 * rel_tol;
  3. outside the range the lookups return the end nodes;
  4. the checked-in header equals what the generator writes now.
Prints the worst error found for each quantity. Exit code 1 on any failure.
"""
import os
import re
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import humid  # noqa: E402

ONE = float(humid.ONE)
NAMES = ("pressure", "density", "ratio")
SWEEP = 1024  # 1/64 degree C in 16.16


def parse_array(text, name):
    m = re.search(name + r"\[kNodeCount\] = \{[^\n]*\n(.*?)\n\};", text, re.S)
    return [int(x) for x in re.findall(r"-?\d+", m.group(1))]


def fail(msg):
    print("FAIL:", msg)
    return 1


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    psy = humid.load_psychrolib()
    text = open(humid.HEADER, encoding="utf-8").read()
    tabs = [parse_array(text, n) for n in ("kSatVapourPressure", "kSatVapourDensity", "kSatHumidityRatio")]
    n = humid.node_count()
    if any(len(t) != n for t in tabs):
        return fail("table lengths %s, expected %d" % ([len(t) for t in tabs], n))

    # 1. nodes
    worst_node = 0.0
    for i in range(n):
        ref = humid.reference(psy, humid.node_temp_c(i))
        for k in range(3):
            worst_node = max(worst_node, abs(tabs[k][i] - ref[k] * ONE))
    if worst_node > 0.5 + 1e-6:
        return fail("a node differs from PsychroLib by %.3f units of 1/65536" % worst_node)
    print("nodes: worst difference %.3f units of 1/65536 (rounding)" % worst_node)

    # 2. sweep through the compiled lookups
    t_lo, t_hi = humid.to_fixed(humid.T_MIN_C), humid.to_fixed(humid.T_MAX_C)
    sweep_t = list(range(t_lo - 65536, t_hi + 65537, SWEEP))
    feed = "\n".join(str(humid.to_fixed(humid.reference(psy, t / ONE)[0])) for t in sweep_t
                     if t_lo < t < t_hi) + "\n"
    out = subprocess.run([sys.argv[1]], input=feed, check=True, capture_output=True,
                         text=True).stdout.splitlines()
    seg = humid.jump_segment()
    worst = {k: 0.0 for k in NAMES + ("dew",)}
    worst_jump = 0.0
    where = {}
    checked = 0
    dew_truth = {}
    for t in sweep_t:
        if t_lo < t < t_hi:
            dew_truth.setdefault(humid.to_fixed(humid.reference(psy, t / ONE)[0]), t / ONE)
    for line in out:
        fields = line.split()
        if fields[0] == "P":
            t, got = int(fields[1]), [int(x) for x in fields[2:5]]
            if t <= t_lo or t >= t_hi:
                end = 0 if t <= t_lo else n - 1
                if got != [tabs[k][end] for k in range(3)]:
                    return fail("outside the range, t=%d is not clamped to the end node" % t)
                continue
            ref = humid.reference(psy, t / ONE)
            in_jump = seg is not None and (t - t_lo) >> humid.STEP_SHIFT == seg
            for k in range(3):
                err = abs(got[k] / ONE - ref[k]) / ref[k]
                if in_jump:
                    worst_jump = max(worst_jump, err)
                elif err > worst[NAMES[k]]:
                    worst[NAMES[k]], where[NAMES[k]] = err, t / ONE
            checked += 1
        else:
            p, dew = int(fields[1]), int(fields[2])
            truth = dew_truth[p]
            if seg is not None and (humid.to_fixed(truth) - t_lo) >> humid.STEP_SHIFT == seg:
                continue  # the triple-point jump: the inverse is ambiguous there
            err = abs(dew / ONE - truth)
            if err > worst["dew"]:
                worst["dew"], where["dew"] = err, truth
    if checked < 1000:
        return fail("probe produced only %d in-range points" % checked)
    bad = 0
    for key in NAMES + ("dew",):
        tol = humid.DEW_TOL_C if key == "dew" else humid.REL_TOL
        ok = worst[key] <= tol
        bad += not ok
        print("%s: worst error %.3g %s (limit %.3g) at %.4f C" %
              (key, worst[key], "degrees C" if key == "dew" else "relative", tol, where[key]),
              "" if ok else " <-- FAIL")
    ok = worst_jump <= 2 * humid.REL_TOL
    bad += not ok
    print("jump segment (triple point, 0.01 C): worst relative error %.3g (limit %.3g)%s" %
          (worst_jump, 2 * humid.REL_TOL, "" if ok else " <-- FAIL"))

    # 4. generator drift
    gen = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gen_humid_tables.py")
    drift = subprocess.run([sys.executable, "-I", gen, "--check"], capture_output=True, text=True)
    if drift.returncode != 0:
        print(drift.stdout.strip())
        bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
