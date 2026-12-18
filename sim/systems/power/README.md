# Power

Electrical power as a network of ports. A prop with a `power` aspect has ports that supply watts (a wall socket's outlet) or draw them (a fan's motor). A seated plug joins the appliance's port to the socket's, and every set of ports joined this way is one network. Each step the system pools each network's supply and hands it to its loads, highest priority first, and publishes how much of what it asked each prop received.

- **State:** none of its own that a later step depends on. The ports and the cables that can join them come from the scene; which cables join them comes from `WorldState::plugSeated`, which `rigid_bodies` owns. What each port received and which network it is in are worked out again every step and kept for the C API.
- **Reads** `plug_seated` (`WorldState::plugSeated`, one flag per scene cable). **Writes** `power_supply` (`WorldState::powerSupply`, one value per placement: the share of what its loads asked that they received, as 0 to 65536, or -1 for a placement with no load). The air system reads it to drive a fan's motor.
- **Inputs:** none. A plug is pulled or seated through `sim_world_input_plug` in `sim/rigid_bodies.h`, because the plug is a body on a Jolt cord; this system sees the result in `plug_seated`.
- **Step** runs at phase 210, after `rigid_bodies` (which seats and pulls plugs, and lets a plug go when its cord pulls the seat harder than the cable's `break_force_n`) and before `air`. It joins ports along every seated cable (a union of ports, each network named by its lowest port index), pools each network's source watts, then serves the loads from priority `critical` down to `low` and within a priority in port order: a load gets all it asks while the pool lasts, the one that empties the pool gets what is left, and the rest get nothing. A source reports its share of what its network drew, by its watts. All of it is whole watts and 64-bit integers.
- **Invariants:** a load never gets more than it asks; a network never hands out more than its sources supply; a port joined to nothing that supplies gets 0; a world with no ports hashes as it did before this system existed.
- **Multiplayer:** no seat sends this system an input. The plug input belongs to `rigid_bodies` and to the seat whose character acts. A joiner needs nothing beyond the snapshot: the networks follow from the scene and `plug_seated`, which the snapshot carries. The host draws what follows from power (a fan's spin, later a lamp's glow) from simulated state and never decides it.
- **C API** is `sim/power.h`: `sim_world_power_port_count`, `sim_world_power_port` and `sim_world_power_supply`.

## Ready for, not built

The format and the step leave room for these without a change of model: a prop's own internal links between its ports (a power strip, a breaker panel), switches and breakers as ports that open, storage that charges from surplus, faults that deliver part of a port's watts, and heat from what a load draws. None of them exists yet.
