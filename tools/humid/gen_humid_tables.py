#!/usr/bin/env python3
"""Generate sim/core/humid_tables.hpp from PsychroLib.

    python -I tools/humid/gen_humid_tables.py            write the header
    python -I tools/humid/gen_humid_tables.py --check    fail if the checked-in header differs

Needs the pinned PsychroLib in .deps/ (cmake -P tools/bootstrap.cmake). Python standard library
only. Parameters are read from tools/humid/humid_tables.json (or --config FILE) and recorded in the
header. Output is byte-for-byte reproducible from PsychroLib plus that file.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import humid  # noqa: E402

PER_LINE = 6
SWEEP_SHIFT = 8  # the header's error figures are measured every 2^-8 degrees C


def rows(values):
    lines = []
    for i in range(0, len(values), PER_LINE):
        lines.append("    " + ", ".join("%d" % v for v in values[i:i + PER_LINE]) + ",")
    return "\n".join(lines)


def render(psy):
    pres, dens, ratio = humid.tables(psy)
    pins = humid.pins()
    n = len(pres)
    t_min = humid.to_fixed(humid.T_MIN_C)
    m = humid.measure(psy, pres, dens, ratio, SWEEP_SHIFT)
    for name, top in zip(("pressure", "density", "ratio"), m["max"]):
        if top >= 32768:
            sys.exit("%s reaches %g at t_max_c, which does not fit 16.16; lower t_max_c" % (name, top))
    return TEMPLATE.format(
        tag=pins["SIM_PSYCHROLIB_TAG"], commit=pins["SIM_PSYCHROLIB_COMMIT"],
        t_min_c=humid.T_MIN_C, t_max_c=humid.T_MAX_C, step_c=(1 << humid.STEP_SHIFT) / humid.ONE,
        n=n, t_min=t_min, t_max=humid.to_fixed(humid.T_MAX_C), shift=humid.STEP_SHIFT,
        pres=rows(pres), dens=rows(dens), ratio=rows(ratio),
        pressure_pa=humid.PRESSURE_PA, sweep=1 << SWEEP_SHIFT,
        max_pres=m["max"][0], max_dens=m["max"][1], max_ratio=m["max"][2],
        rel_pres=m["rel"][0], rel_dens=m["rel"][1], rel_ratio=m["rel"][2], dew=m["dew_c"],
        j_pres=m["jump_rel"][0], j_dens=m["jump_rel"][1], j_ratio=m["jump_rel"][2])


TEMPLATE = """\
#pragma once

// Saturated humid air, as 16.16 fixed-point lookup tables. GENERATED FILE: do not edit.
//
// Source: PsychroLib {tag} (commit {commit}), SI units, ASHRAE Handbook Fundamentals 2017 ch. 1
// eqn 5 and 6. PsychroLib is MIT licensed; its equations and coefficients are
// Copyright (c) 2017 ASHRAE Handbook Fundamentals. It is a tool dependency only and is never
// linked into the simulation: only these numbers are.
//
// Parameters (tools/humid/humid_tables.json): t_min_c {t_min_c:g}, t_max_c {t_max_c:g}, step_shift {shift},
// pressure_pa {pressure_pa:g}. Change the file and regenerate; do not edit this header.
// Range:      {t_min_c:g} to {t_max_c:g} degrees C, {n} nodes {step_c:g} degrees C apart.
// Inputs:     temperature in degrees C, 16.16 fixed point. Outside the range the end node is used.
// Pressure:   kSatVapourPressure, saturation vapour pressure over water (over ice at or below
//             0.01 C), hPa, 16.16. hPa keeps it inside 16.16 (32768 hPa) for any water temperature.
//             Value at {t_max_c:g} C: {max_pres:.6g} hPa.
// Density:    kSatVapourDensity, saturation vapour density, g/m3, 16.16. It is pws / (Rv T) with
//             Rv = R_DA / 0.621945 (PsychroLib's own constants). Value at {t_max_c:g} C: {max_dens:.6g} g/m3.
// Ratio:      kSatHumidityRatio, humidity ratio of saturated air, g of water per kg of dry air,
//             16.16, at the total pressure {pressure_pa:g} Pa above (PsychroLib GetSatHumRatio).
//             Value at {t_max_c:g} C: {max_ratio:.6g} g/kg.
// Dew point:  dewPoint takes a vapour pressure in hPa (16.16) and returns degrees C (16.16).
// Resolution: linear interpolation between nodes; table values rounded to the nearest 1/65536.
//             Measured by the generator against PsychroLib over the whole range, every 1/{sweep}
//             degree (worst relative error of the interpolated value):
//               pressure {rel_pres:.2g}, density {rel_dens:.2g}, ratio {rel_ratio:.2g};
//               dew point (fed PsychroLib's pressures) {dew:.2g} degrees C.
//             The segment holding the ice/water jump PsychroLib has at the triple point (0.01 C)
//             cannot follow it: pressure {j_pres:.2g}, density {j_dens:.2g}, ratio {j_ratio:.2g}.
// Regenerate: python -I tools/humid/gen_humid_tables.py
// Check:      python -I tools/humid/gen_humid_tables.py --check   (also ctest -L humid)
// The oracle test (tools/humid/test_humid_tables.py) compares this file with PsychroLib.

#include <cstdint>

namespace sim::humid
{{
using Fixed = std::int32_t; // 16.16

inline constexpr int kNodeCount = {n};
inline constexpr Fixed kTempMin = {t_min};  // degrees C, first node
inline constexpr Fixed kTempMax = {t_max};  // degrees C, last node
inline constexpr int kStepShift = {shift};      // node spacing is 1 << kStepShift in 16.16

inline constexpr Fixed kSatVapourPressure[kNodeCount] = {{ // hPa
{pres}
}};

inline constexpr Fixed kSatVapourDensity[kNodeCount] = {{ // g/m3
{dens}
}};

inline constexpr Fixed kSatHumidityRatio[kNodeCount] = {{ // g/kg dry air, at the pressure above
{ratio}
}};

namespace detail
{{
inline Fixed interpolate(const Fixed* table, Fixed tempC)
{{
    if (tempC <= kTempMin)
        return table[0];
    if (tempC >= kTempMax)
        return table[kNodeCount - 1];
    const std::int64_t offset = static_cast<std::int64_t>(tempC) - kTempMin;
    const int i = static_cast<int>(offset >> kStepShift);
    const std::int64_t frac = offset & ((std::int64_t{{1}} << kStepShift) - 1);
    const std::int64_t a = table[i];
    const std::int64_t b = table[i + 1];
    return static_cast<Fixed>(a + (((b - a) * frac) >> kStepShift));
}}
}} // namespace detail

// Saturation vapour pressure, hPa, at tempC (degrees C).
inline Fixed satVapourPressure(Fixed tempC)
{{
    return detail::interpolate(kSatVapourPressure, tempC);
}}

// Saturation vapour density, g/m3, at tempC (degrees C).
inline Fixed satVapourDensity(Fixed tempC)
{{
    return detail::interpolate(kSatVapourDensity, tempC);
}}

// Humidity ratio of saturated air, g/kg dry air, at tempC (degrees C), at the table's pressure.
inline Fixed satHumidityRatio(Fixed tempC)
{{
    return detail::interpolate(kSatHumidityRatio, tempC);
}}

// Dew point, degrees C, of air whose water vapour partial pressure is vapourHpa (hPa): the
// temperature at which that pressure is the saturation pressure. Clamps to the table range.
inline Fixed dewPoint(Fixed vapourHpa)
{{
    if (vapourHpa <= kSatVapourPressure[0])
        return kTempMin;
    if (vapourHpa >= kSatVapourPressure[kNodeCount - 1])
        return kTempMax;
    int lo = 0;
    int hi = kNodeCount - 1; // table[lo] <= vapourHpa < table[hi]
    while (hi - lo > 1)
    {{
        const int mid = (lo + hi) / 2;
        if (kSatVapourPressure[mid] <= vapourHpa)
            lo = mid;
        else
            hi = mid;
    }}
    const std::int64_t span = static_cast<std::int64_t>(kSatVapourPressure[hi]) - kSatVapourPressure[lo];
    const std::int64_t into = static_cast<std::int64_t>(vapourHpa) - kSatVapourPressure[lo];
    const std::int64_t step = std::int64_t{{1}} << kStepShift;
    return static_cast<Fixed>(kTempMin + static_cast<std::int64_t>(lo) * step + (into * step) / span);
}}
}} // namespace sim::humid
"""


def main():
    if "--config" in sys.argv:
        humid.configure(sys.argv[sys.argv.index("--config") + 1])
    text = render(humid.load_psychrolib())
    if "--check" in sys.argv[1:]:
        try:
            current = open(humid.HEADER, encoding="utf-8", newline="").read()
        except OSError:
            current = None
        if current != text:
            print("sim/core/humid_tables.hpp does not match the generator output.")
            print("Run: python -I tools/humid/gen_humid_tables.py")
            return 1
        print("humid tables match the generator")
        return 0
    with open(humid.HEADER, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print("wrote", humid.HEADER)
    return 0


if __name__ == "__main__":
    sys.exit(main())
