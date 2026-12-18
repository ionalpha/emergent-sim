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

## Compare grid sizes

Run `ctest --preset windows -R world.costs -V` to compare 1,920 and 15,360 cells. Each row gives total microseconds for 120 simulation steps and 120 separate whole-world hashes on the resulting state. Field bytes count one CPU heat field. Timings vary by machine and stay out of replay hashes.

## Find the first step where two runs differ

Use `sim_world_clone(world)` to take an independent in-memory copy at a step boundary. It includes pending inputs. Step both worlds with the same actions and compare `sim_world_state_hash` after each step. At the first difference, enumerate `sim_world_system_name` from index zero until it returns null and compare `sim_world_system_hash` for each name. If all private hashes match, check the shared object table and input queues. Free both worlds with `sim_world_destroy`.
