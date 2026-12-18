# Working on Reality Sim

Start with the [build instructions](../README.md#build-and-run).

## Where the code lives

- [sim/include/sim](../sim/include/sim/) exposes the C API. Start with `sim.h` for the world and `compute.h` for GPU work.
- [sim/scene](../sim/scene/) loads scenes such as [the room](../content/scenes/room/scene.json) and [the water room](../content/scenes/water_room/bundle.json).
- [sim/core](../sim/core/) provides maths, hashing and grid indexing.
- [sim/world](../sim/world/) owns the object table, input queues, step order and state hash.
- [sim/systems](../sim/systems/) contains heat, moisture, rigid bodies and characters. Each directory has its own README, tests and `system.cmake`.
- [hosts](../hosts/) contains the Godot project, its GDExtension and the headless runner. Both hosts drive the simulation through the C API.
- [tests](../tests/) exercises the whole world.

Systems communicate through the world. For example, the character system asks the world for a raycast. The rigid body system answers it, so character code never needs to call Jolt directly. Read the [system contracts](contracts.md) before choosing when a new rule runs.

## Compare grid sizes and check costs

Run `build/windows/tests/Release/sim_costs report 7` for the median step and hash time over 7 runs on four workloads: the bare room at 1,920 and 15,360 cells, the shipped room with a walking character, and the water room with a wipe every 30 steps. Timings vary by machine and stay out of replay hashes. `ctest --preset windows -L '^perf$' -V` checks allocation counts, state hashes and the relative cost of heat diffusion. [Performance guards](performance.md) gives their budgets and scope.

## Find the first step where two runs differ

Use `sim_world_clone(world)` to take an independent in-memory copy at a step boundary. It includes pending inputs. Step both worlds with the same actions and compare `sim_world_state_hash` after each step. At the first difference, enumerate `sim_world_system_name` from index zero until it returns null and compare `sim_world_system_hash` for each name. If all private hashes match, check the shared object table and input queues. Free both worlds with `sim_world_destroy`.
