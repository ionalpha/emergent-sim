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
CONFIG_PATH = os.path.join(os.path.dirname(os.path.abspath(__file__)), "humid_tables.json")
T_MIN_C = T_MAX_C = STEP_SHIFT = PRESSURE_PA = None


def configure(path=None):
    global CONFIG_PATH, T_MIN_C, T_MAX_C, STEP_SHIFT, PRESSURE_PA
    if path:
        CONFIG_PATH = os.path.abspath(path)
    with open(CONFIG_PATH, encoding="utf-8") as f:
        cfg = json.load(f)
    T_MIN_C, T_MAX_C = float(cfg["t_min_c"]), float(cfg["t_max_c"])
    STEP_SHIFT, PRESSURE_PA = int(cfg["step_shift"]), float(cfg["pressure_pa"])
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


def vapour_density_g_m3(psy, t_c):
    """Saturation vapour density, g/m3, from PsychroLib's saturation pressure and its gas constants.

    PsychroLib has no density function. Its ideal-gas relations imply a water vapour gas constant
    of R_DA / 0.621945, so density = pws / (Rv * T)."""
    r_v = psy.R_DA_SI / VAPOUR_RATIO  # J/(kg K)
    pws = psy.GetSatVapPres(t_c)      # Pa
    return 1000.0 * pws / (r_v * psy.GetTKelvinFromTCelsius(t_c))


def tables(psy):
    """Pressure (Pa), vapour density (g/m3) and humidity ratio (g/kg dry air) at each node."""
    n = node_count()
    pres = [to_fixed(psy.GetSatVapPres(node_temp_c(i))) for i in range(n)]
    dens = [to_fixed(vapour_density_g_m3(psy, node_temp_c(i))) for i in range(n)]
    ratio = [to_fixed(1000.0 * psy.GetSatHumRatio(node_temp_c(i), PRESSURE_PA)) for i in range(n)]
    return pres, dens, ratio


configure()
