# heat

Heat diffusing through the room's air, cell by cell, from the radiator.

- **State:** one 16.16 fixed-point temperature per grid cell, double-buffered.
- **Reads from the world:** the room description (grid size, conductivity, radiator cell).
- **Writes to the world:** nothing yet. Objects will exchange heat with their cells next.
- **Inputs:** none.
- **Step:** the Slang kernel `kernels/heat_diffuse.slang`, run on the CPU from its generated C++.
  The same kernel compiles to SPIR-V for the GPU. `heat_gpu.cpp` runs it on whatever GPU the host
  provides through `SimComputeHost` (`sim/compute.h`), so no engine code is needed here;
  `hosts/godot/tests/gpu_parity.tscn` checks the GPU and CPU give the same bytes.
- **Invariant:** total heat changes by exactly the radiator's output each step. Diffusion moves
  heat and never creates or destroys it.
- **C API:** `sim/heat.h`.
