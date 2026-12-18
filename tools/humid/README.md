# Humid-air tables

`sim/core/humid_tables.hpp` holds saturation vapour pressure, saturation vapour density and
saturated humidity ratio against temperature as 16.16 fixed-point tables, plus integer lookups
(`satVapourPressure`, `satVapourDensity`, `satHumidityRatio`, `dewPoint`). The simulation never
sees PsychroLib; only these numbers.

- `humid_tables.json`: range, resolution and air pressure the table is built with. The generated
  header repeats them in its comment.
- `gen_humid_tables.py`: writes the header from PsychroLib (`--check` fails if it is stale,
  `--config FILE` uses another parameter file).
- `test_humid_tables.py` and `humid_probe.cpp`: the oracle. The probe prints what the real C++
  lookups return; the test compares that with PsychroLib and prints the worst error.

PsychroLib is pinned in `cmake/Versions.cmake` and fetched into `.deps/` by
`cmake -P tools/bootstrap.cmake`. Without it the two tests (`ctest -L humid`) are reported as skipped.
