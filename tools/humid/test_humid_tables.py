#!/usr/bin/env python3
"""Oracle test: sim/core/humid_tables.hpp against PsychroLib.

    python -I tools/humid/test_humid_tables.py <path to humid_probe>

Checks, in order:
  1. every table node is PsychroLib's value rounded to 16.16 (within one unit);
  2. the real C++ lookups (via humid_probe), swept in 1/64 degree steps, stay within tolerance of
     PsychroLib (dew points are fed PsychroLib's saturation pressures and must return the temperature): saturation pressure and density as a relative error, dew point in degrees C;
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

REL_TOL = 1e-4      # fraction of the true value; linear interpolation at 0.25 C, worst on the ice branch
DEW_TOL_C = 0.01    # degrees C
ONE = float(humid.ONE)
STEP_C = (1 << humid.STEP_SHIFT) / ONE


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
    psy = humid.load_psychrolib()  # parameters: tools/humid/humid_tables.json
    text = open(humid.HEADER, encoding="utf-8").read()
    pres = parse_array(text, "kSatVapourPressure")
    dens = parse_array(text, "kSatVapourDensity")
    ratio = parse_array(text, "kSatHumidityRatio")
    n = humid.node_count()
    if len(pres) != n or len(dens) != n or len(ratio) != n:
        return fail("table length %d/%d, expected %d" % (len(pres), len(dens), n))

    # 1. nodes
    worst_node = 0.0
    for i in range(n):
        t = humid.node_temp_c(i)
        for got, want in ((pres[i], psy.GetSatVapPres(t)), (dens[i], humid.vapour_density_g_m3(psy, t)),
                         (ratio[i], 1000.0 * psy.GetSatHumRatio(t, humid.PRESSURE_PA))):
            worst_node = max(worst_node, abs(got - want * ONE))
    if worst_node > 0.5 + 1e-6:
        return fail("a node differs from PsychroLib by %.3f units of 1/65536" % worst_node)
    print("nodes: worst difference %.3f units of 1/65536 (rounding)" % worst_node)

    # 2. sweep through the compiled lookups
    t_lo, t_hi = humid.to_fixed(humid.T_MIN_C), humid.to_fixed(humid.T_MAX_C)
    # Dew points are looked up for PsychroLib's own saturation pressures, so the answer must be the
    # temperature they came from.
    dew_in = []
    for t_fixed in range(t_lo - 65536, t_hi + 65537, 1024):
        t_c = t_fixed / ONE
        if -100 <= t_c <= 200:
            dew_in.append((t_fixed, humid.to_fixed(psy.GetSatVapPres(t_c))))
    feed = chr(10).join(str(p) for _, p in dew_in) + chr(10)
    out = subprocess.run([sys.argv[1]], input=feed, check=True,
                         capture_output=True, text=True).stdout.splitlines()
    dew_truth = {}
    for t_fixed, p in dew_in:
        dew_truth.setdefault(p, t_fixed / ONE)
    worst = {"ratio": 0.0, "pressure": 0.0, "density": 0.0, "dew": 0.0}
    where = {}
    worst_jump = 0.0
    checked = 0
    for line in out:
        kind, a, b, *rest = line.split()
        a, b = int(a), int(b)
        if kind == "P":
            c, r = int(rest[0]), int(rest[1])
            if a <= t_lo or a >= t_hi:
                end = 0 if a <= t_lo else n - 1
                if (b, c, r) != (pres[end], dens[end], ratio[end]):
                    return fail("outside the range, t=%d is not clamped to the end node" % a)
                continue
            t = a / ONE
            if 0.0 <= t < STEP_C:
                # PsychroLib's ice and water equations jump at the triple point (0.01 C), and a
                # linear segment cannot follow a jump. Measured apart, reported below.
                for got, want in ((b, psy.GetSatVapPres(t)), (c, humid.vapour_density_g_m3(psy, t))):
                    worst_jump = max(worst_jump, abs(got / ONE - want) / want)
                continue
            for key, got, want in (("pressure", b, psy.GetSatVapPres(t)),
                                   ("density", c, humid.vapour_density_g_m3(psy, t)),
                                   ("ratio", r, 1000.0 * psy.GetSatHumRatio(t, humid.PRESSURE_PA))):
                err = abs(got / ONE - want) / want
                if err > worst[key]:
                    worst[key], where[key] = err, t
            checked += 1
        else:
            if a <= pres[0] or a >= pres[-1]:
                continue
            if pres[int(round((0.0 - humid.T_MIN_C) / STEP_C))] <= a < pres[int(round((STEP_C - humid.T_MIN_C) / STEP_C))]:
                continue  # the triple-point jump again: the inverse is ambiguous there
            ref = dew_truth[a]
            err = abs(b / ONE - ref)
            if err > worst["dew"]:
                worst["dew"], where["dew"] = err, a / ONE
    if checked < 5000:
        return fail("probe produced only %d in-range points" % checked)
    bad = 0
    for key, tol, unit in (("pressure", REL_TOL, "relative"), ("density", REL_TOL, "relative"), ("ratio", REL_TOL, "relative"),
                           ("dew", DEW_TOL_C, "degrees C")):
        ok = worst[key] <= tol
        bad += not ok
        print("%s: worst error %.3g %s (limit %.3g) at %.4f %s" %
              (key, worst[key], unit, tol, where[key], "Pa" if key == "dew" else "C"),
              "" if ok else " <-- FAIL")

    print("segment 0 to 0.25 C (triple-point jump in PsychroLib): worst relative error %.3g" % worst_jump)
    if worst_jump > 1e-4:
        bad += 1

    # 4. generator drift
    gen = os.path.join(os.path.dirname(os.path.abspath(__file__)), "gen_humid_tables.py")
    drift = subprocess.run([sys.executable, "-I", gen, "--check"], capture_output=True, text=True)
    if drift.returncode != 0:
        print(drift.stdout.strip())
        bad += 1
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
