# heat

Heat diffusing through the room's air, cell by cell, from the scene's air heater (the radiator).

- **State:** one 16.16 fixed-point temperature per grid cell, double-buffered, and the running sum
  of everything the heater has added (hashed, and restored by `restoreFrom`).
- **Reads from the world:** the room description (grid size, conductivity, source cell and the
  degrees it adds per step, which the loader works out from the heater's `power_w`). If the scene's
  air heater has a switch, it reads that heater's flag in `WorldState::heaterOn` (the heater system
  owns it; heat reads the snapshot, so a switch applied in step N reaches the air in step N+1).
  If the heater has a `max_c`, the amount added in a step is cut so the source cell does not pass
  it; a cell already past it gets nothing. The GPU mirror takes fixed parameters, so it matches an
  always-on, unlimited heater only.
- **Writes to the world:** `WorldState::airTemperatureFixed`, the grid mean in 16.16 Celsius rounded
  down, refreshed at the end of every good step (and at creation and restore), so moisture reads it
  after heat. A step that would break the range sets `WorldState::fault`.
- **Inputs:** none.
- **Step:** the Slang kernel `kernels/heat_diffuse.slang`, run on the CPU from its generated C++.
  The same kernel compiles to SPIR-V for the GPU. `heat_gpu.cpp` runs it on whatever GPU the host
  provides through `SimComputeHost` (`sim/compute.h`), so no engine code is needed here;
  `hosts/godot/tests/gpu_parity.tscn` checks the GPU and CPU give the same bytes.
- **Range:** a cell holds at most `SIM_HEAT_MAX_ABS` (2^26 - 1, a little under 1024 degrees) in
  either sign, so `(other - self) * k` cannot wrap int32. A description past it is refused. A step
  whose result passes it faults the world and commits nothing.
- **Measure:** `grid_energy_mj` and `source_mj` in millijoules. A cell holds `cell_size^3` m^3 of air
  at 1,206,000 mJ per m^3 per K. Any other key answers `INT64_MIN`.
- **Chunks:** `SimHeatChunks` cuts the grid into cubes, each with a one-cell halo. Halos are copied
  from the neighbours' faces (a wall copies the chunk's own face) before every step, then the
  unchanged kernel runs per chunk, so the result is bit-identical to one continuous grid. A chunk
  whose last compute changed nothing, whose halo is unchanged and that holds no source sleeps;
  `add` or a changed neighbour face wakes it. Sleeping never changes a value.
  `sim_heat_chunks_gpu_create` mirrors a chunked field on the GPU as one continuous grid.
- **Invariant:** total heat changes by exactly the radiator's output each step, so
  `grid_energy_mj - source_mj` is constant. Diffusion moves heat and never creates or destroys it.
- **Multiplayer:** no inputs; every temperature is simulated state, computed on every machine and
  never sent. A joiner gets the grid from the snapshot. Peers may run the kernel on different
  hardware (one on a GPU, one on the CPU), so the GPU and CPU must give the same bytes on every
  vendor, which is why the kernel is integer fixed point.
- **C API:** `sim/heat.h`.
