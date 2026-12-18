# Performance guards

`tests/world/costs.cpp` builds the `sim_costs` program. It has three modes, and the first two are CTest tests labelled `perf`.

## Invocation

```
cmake --build --preset linux --target sim_costs
ctest --preset linux -L '^perf$' --no-tests=error -V      # perf.work and perf.ratio
build/linux/tests/Release/sim_costs report 7                      # medians over 7 runs, prints only
```

Use `windows` and `build/windows/tests/Release/sim_costs.exe` on Windows. The tests need only the headless configuration, so they register with Godot off. Every mode exits non-zero on failure; no output pattern decides a result.

## What each mode checks

| Test | Signal | Fails when |
|---|---|---|
| `perf.work` | Heap allocations counted by a replacement `operator new` (calls, not time), and the state hash, for four workloads | a budget is passed, or a hash differs from the pinned value |
| `perf.ratio` | Time of the 8x-cell heat step divided by a plain C++ loop doing the same arithmetic, best of 9 runs | the ratio passes 6 |
| `report` | Median step and hash microseconds per workload | never; it is for before and after tables |

The workloads: the bare room at 1,920 cells (`bare_1x`) and 15,360 cells (`bare_8x`), the shipped room with a walking character (`room`), and the water room bundle with a wipe every 30 steps (`water_room`). Each runs 30 warmup steps and 240 counted steps from a fixed script. The water room run must also report `wiped_mg > 0`, so the moisture path is known to have run.

## Budgets and scope

- Steps: 0 allocations over 240 steps in the bare rooms; at most 4 in the two content rooms (one small one-off is seen). Jolt allocates through its own hooks and is not counted, so the figure covers this library's strings, vectors and streams.
- Hashes: 0 allocations per `sim_world_state_hash`. The rigid-body hash streams Jolt's `SaveState` bytes straight into the hasher instead of copying them through a stream and a string first. The old path made 3 to 9 allocations per hash and about 10 KB in the room.
- Pinned hashes: after the scripted steps each workload must hash to the value in `costs.cpp`. A change to step semantics, hashing or content moves them; update them only with a deliberate behaviour change, and say so in the pull request. They hold in Debug and Release.
- The ratio test reads wall time, so it is not machine independent. Comparing two loops in one process reduces the effect of CPU speed. Compiler choices and competing workloads can still affect the result. The old per-neighbour vector kernel measured about 9.7; the current one about 3.3. In a Debug build the test returns 77 and CTest reports it skipped.

The ratio guards the heat kernel in `sim/systems/heat/kernels/heat_diffuse.slang`, which is also the GPU kernel. Allocation counts catch hash and step regressions; they cannot see a slower kernel, which is why the ratio test exists.

## Measured effect

AMD Ryzen 7 7800X3D, 63 GB, Windows 11, MSVC (Visual Studio 2022) Release. Median of three `report 7` runs, microseconds per step or per hash. State hashes are identical before and after.

| Workload | Step before | Step after | Hash before | Hash after |
|---|---|---|---|---|
| bare_1x | 153 | 49 | 10.2 | 9.1 |
| bare_8x | 1237 | 384 | 59 | 56 |
| room | 150 | 62 | 23 | 16 |
| water_room | 162 | 59 | 22 | 15.6 |

The step time was dominated by the heat kernel's CPU build: it made a vector per neighbour and tested each with `any()`. The kernel now compares per axis, which is the same arithmetic. Heat also sums the field while it range-checks it, so the air temperature no longer needs a second pass.
