# Bundle format v1 (the water room)

Start with [bundle.json](bundle.json), the water room. The bundle is one self-contained file: the other way to describe a room, beside the file-per-prop format in [content/README.md](../../README.md). Both end in the same world. A bundle is checked and parsed by `sim/scene/bundle.cpp`; it carries the water behaviour of its materials (capacity, film, wipes, surface temperature) that the file-per-prop format does not describe yet. Hosts pass at most 65,536 bytes to `sim_scene_validate` for a field-specific error or `sim_world_create_scene` to build a world. The simulation never opens a file.

A scene names its grid, heat settings, air, limits, materials and props. Material references are local to the file. Give every prop a stable ID. Keep array order fixed when comparing physics replays because it sets body creation order.

- `grid.cells` gives three counts, each 1 to 512 and at most 16,777,216 cells together. `cell_size_m` gives the edge length.
- `heat.ambient_c` sets initial air temperature. A source specifies its cell and degrees added per tick. Conductivity and divisor are kernel coefficients.
- `air.humidity_permille` gives the initial fraction of saturation in thousandths. An open boundary removes `export_permille` thousandths of vapour per step.
- Up to 64 materials can supply density, specific heat and [water properties](../systems/moisture/README.md).
- Up to 512 props supply a material, centre `at` and shape dimensions `half` in metres. Boxes use half extents. Capsules use radius and cylinder half-height. Optional `initial_c` and `water_mg` set the starting state.
- `limits.max_bodies` includes runtime character mirrors. Check `sim_world_ok` after stepping and use `sim_world_fault` for diagnostics.

To test a new absorbent object, copy the photograph prop, give it a different ID and position, and change its material. Read `holder:<id>` through `sim_world_measure` before and after stepping.
