"""Shared pieces of the humid-air table tools: loading PsychroLib and the table definition.

PsychroLib is a build-time reference only. It is fetched into .deps/ by tools/bootstrap.cmake and
never linked or included by anything under sim/.
"""
import importlib.util
import json
import math
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
HEADER = os.path.join(ROOT, "sim", "core", "humid_tables.hpp")

# Table parameters come from tools/humid/humid_tables.json (or --config), not from this script:
#   t_min_c, t_max_c  range of the table, degrees C
#   step_shift        node spacing is 2^-(16 - step_shift) degrees C (14 gives 0.25 C)
#   pressure_pa       total air pressure for the humidity ratio table, Pa
#   rel_tol, dew_tol_c  limits the oracle test holds the lookups to (relative; degrees C)
CONFIG_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "humid_tables.json")
T_MIN_C = T_MAX_C = STEP_SHIFT = PRESSURE_PA = REL_TOL = DEW_TOL_C = None


def configure(path=None):
    global CONFIG_PATH, T_MIN_C, T_MAX_C, STEP_SHIFT, PRESSURE_PA, REL_TOL, DEW_TOL_C
    if path:
        CONFIG_PATH = os.path.abspath(path)
    with open(CONFIG_PATH, encoding="utf-8") as f:
        cfg = json.load(f)
    T_MIN_C, T_MAX_C = float(cfg["t_min_c"]), float(cfg["t_max_c"])
    STEP_SHIFT, PRESSURE_PA = int(cfg["step_shift"]), float(cfg["pressure_pa"])
    REL_TOL, DEW_TOL_C = float(cfg["rel_tol"]), float(cfg["dew_tol_c"])
    if not (0 < STEP_SHIFT < 16 and T_MIN_C < T_MAX_C and PRESSURE_PA > 0):
        sys.exit("bad humid table parameters in %s" % CONFIG_PATH)
    if (T_MAX_C - T_MIN_C) * (1 << 16) % (1 << STEP_SHIFT) or T_MIN_C * (1 << 16) != int(T_MIN_C * (1 << 16)):
        sys.exit("range must be a whole number of steps and representable in 16.16")


ONE = 1 << 16            # 16.16 fixed point
VAPOUR_RATIO = 0.621945  # ratio of molecular masses used inside PsychroLib (GetSatHumRatio)


def pins():
    """The pinned PsychroLib tag, read from cmake/Versions.cmake."""
    text = open(os.path.join(ROOT, "cmake", "Versions.cmake"), encoding="utf-8").read()
    out = {}
    for line in text.splitlines():
        if line.startswith("set(SIM_PSYCHROLIB_"):
            key, val = line[4:].rstrip(")").split(None, 1)
            out[key] = val.strip().strip('"')
    return out


def load_psychrolib(path=None):
    if path is None:
        tag = pins()["SIM_PSYCHROLIB_TAG"]
        path = os.path.join(ROOT, ".deps", "psychrolib-" + tag, "psychrolib.py")
    if not os.path.isfile(path):
        print("psychrolib not found at %s" % path)
        print("run: cmake -P tools/bootstrap.cmake")
        sys.exit(77)  # CTest reports 77 as skipped
    spec = importlib.util.spec_from_file_location("psychrolib", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    mod.SetUnitSystem(mod.SI)
    return mod


def to_fixed(x):
    """Nearest 16.16 value, halves rounded up."""
    return int(math.floor(x * ONE + 0.5))


def node_count():
    return int(round((T_MAX_C - T_MIN_C) * ONE / (1 << STEP_SHIFT))) + 1


def node_temp_c(i):
    return T_MIN_C + i * (1 << STEP_SHIFT) / ONE


def reference(psy, t_c):
    """PsychroLib's values at t_c, as floats: (pressure hPa, density g/m3, humidity ratio g/kg)."""
    pws = psy.GetSatVapPres(t_c)                                  # Pa
    r_v = psy.R_DA_SI / VAPOUR_RATIO                              # J/(kg K); PsychroLib has no
    density = 1000.0 * pws / (r_v * psy.GetTKelvinFromTCelsius(t_c))  # density, so pws / (Rv T)
    ratio = 1000.0 * psy.GetSatHumRatio(t_c, PRESSURE_PA)
    return pws / 100.0, density, ratio


def tables(psy):
    """Pressure (hPa), vapour density (g/m3), humidity ratio (g/kg dry air) at each node, 16.16."""
    cols = ([], [], [])
    for i in range(node_count()):
        for col, v in zip(cols, reference(psy, node_temp_c(i))):
            col.append(to_fixed(v))
    return cols


def interpolate(table, t_fixed):
    """Python mirror of the C++ lookup in the generated header (same integer arithmetic)."""
    t_lo = to_fixed(T_MIN_C)
    if t_fixed <= t_lo:
        return table[0]
    if t_fixed >= to_fixed(T_MAX_C):
        return table[-1]
    off = t_fixed - t_lo
    i, frac = off >> STEP_SHIFT, off & ((1 << STEP_SHIFT) - 1)
    return table[i] + (((table[i + 1] - table[i]) * frac) >> STEP_SHIFT)


def dew_point(pres, p_fixed):
    """Python mirror of dewPoint in the generated header."""
    if p_fixed <= pres[0]:
        return to_fixed(T_MIN_C)
    if p_fixed >= pres[-1]:
        return to_fixed(T_MAX_C)
    lo, hi = 0, len(pres) - 1
    while hi - lo > 1:
        mid = (lo + hi) // 2
        if pres[mid] <= p_fixed:
            lo = mid
        else:
            hi = mid
    step = 1 << STEP_SHIFT
    return to_fixed(T_MIN_C) + lo * step + ((p_fixed - pres[lo]) * step) // (pres[hi] - pres[lo])


def jump_segment():
    """Index of the node segment holding PsychroLib's ice/water jump at 0.01 C, or None."""
    t = 0.01
    if not (T_MIN_C <= t < T_MAX_C):
        return None
    return int((t - T_MIN_C) * ONE) >> STEP_SHIFT


def measure(psy, pres, dens, ratio, sweep_shift=8):
    """Worst interpolation errors against PsychroLib over a sweep of 2^-sweep_shift C.

    Returns {"max": [..per table..], "rel": [..], "jump_rel": [..], "dew_c": float}. Relative
    errors exclude the one segment that straddles the triple-point jump (reported as jump_rel).
    dew_c feeds PsychroLib's saturation pressures to the dewPoint lookup."""
    seg = jump_segment()
    tabs = (pres, dens, ratio)
    rel, jump, dew = [0.0] * 3, [0.0] * 3, 0.0
    t_lo, t_hi = to_fixed(T_MIN_C), to_fixed(T_MAX_C)
    for t in range(t_lo + 1, t_hi, 1 << (16 - sweep_shift)):
        ref = reference(psy, t / ONE)
        in_jump = seg is not None and (t - t_lo) >> STEP_SHIFT == seg
        for k in range(3):
            err = abs(interpolate(tabs[k], t) / ONE - ref[k]) / ref[k]
            if in_jump:
                jump[k] = max(jump[k], err)
            else:
                rel[k] = max(rel[k], err)
        if not in_jump:
            dew = max(dew, abs(dew_point(pres, to_fixed(ref[0])) - t) / ONE)
    return {"max": [t_[-1] / ONE for t_ in tabs], "rel": rel, "jump_rel": jump, "dew_c": dew}


configure()
