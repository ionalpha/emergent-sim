# Humid-air tables

`sim/core/humid_tables.hpp` holds saturation vapour pressure (hPa), saturation vapour density (g/m3) and
saturated humidity ratio (g/kg dry air) against temperature as 16.16 fixed-point tables, plus integer lookups
(`satVapourPressure`, `satVapourDensity`, `satHumidityRatio`, `dewPoint`). The simulation never
sees PsychroLib; only these numbers.

- `humid_tables.json`: range, resolution, air pressure and the oracle's error limits. The generated
  header repeats the build parameters and the errors the generator measured, so nothing in it is
  typed by hand. Pressure is in hPa because Pa overflows 16.16 at about 71 C; the range reaches 95 C
  so a radiator panel or a kettle is inside the table.
- `gen_humid_tables.py`: writes the header from PsychroLib (`--check` fails if it is stale,
  `--config FILE` uses another parameter file).
- `test_humid_tables.py` and `humid_probe.cpp`: the oracle. The probe prints what the real C++
  lookups return; the test compares that with PsychroLib and prints the worst error.

PsychroLib is pinned in `cmake/Versions.cmake` and fetched into `.deps/` by
`cmake -P tools/bootstrap.cmake`. Without it the two tests (`ctest -L humid`) are reported as skipped.
