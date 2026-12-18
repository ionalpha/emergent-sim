# rigid_bodies

Solid objects that fall, stack, slide and get knocked about, stepped by Jolt Physics.

- **Aspect:** owns `body` (`aspects.body` in a prop.json: static, continuous, collision box or cylinder, convex radius), the one aspect every prop must have. Fields and ranges are in [content/props/README.md](../../../content/props/README.md#body).

- **State:** a Jolt `PhysicsSystem` built with `CROSS_PLATFORM_DETERMINISTIC`, one body per object.
- **Reads from the world:** the scene the world was created from: gravity (m/s^2), the room shell
  (thickness, convex radius, material) and every placed prop, with its box or Y-axis cylinder, convex radius,
  static/continuous flags and material (density kg/m^3, friction, restitution); every object
  another system owns (characters), which it mirrors as a kinematic body following that object's
  pose; `Shake` inputs. Every one of these numbers comes from `content/`, none is a constant here.
  Still constants in this file: the solver capacities, the temporary allocator size, the
  broad-phase layers, and the foreign body's convex radius and density.
- **Chains:** a scene's `chains` become Jolt constraints between the bodies above: ball (`point`) or
  swing-twist joints, the first link to the world at the anchor, each next one to the link above, the
  lamp to the last. A chain's bodies share a collision group that switches off collisions among
  themselves, so only the lamp and links touch the room. Constraints are created in scene order after
  every body, and each carries its own solver iteration overrides (`kJointVelocitySteps` 40,
  `kJointPositionSteps` 10), so a chain is solved the same way on every machine and worlds without a
  chain keep Jolt's defaults. `SaveState` writes constraint state, so the hash and the snapshot
  cover chains with no extra code. A towel hung by a corner can reuse `addPointJoint` and
  `addSwingTwistJoint`, which join any two bodies (or one body and the world) at a world point.
- **Blinds:** a scene's `blinds` use the same joints: for each slat, two cord links joined at the
  top to the world (first slat) or the slat above, then the slat joined to the bottom of both. Built
  after the chains, in scene order, with the same solver overrides and one collision group per blind.
- **Joints and drives:** a scene's `joints` are Jolt hinges between two named placements, or one
  placement and the world, built after the blinds in scene order with the same solver overrides.
  Each set of joined bodies shares one collision group with collisions among its members switched
  off. A hinge with a motor adds a row to `WorldState::drives` (the table this system owns):
  `speed` motors run Jolt's velocity motor at the target with a torque limit that falls linearly
  from `max_torque_n_m` at rest to zero at the target (an electric motor's curve), so a rotor
  eases up to speed, coasts against `friction_n_m` when switched off and stalls against an obstacle; `sweep`
  motors run the position motor and move its target back and forth across the range, scaled by the
  geared rotor's measured speed over its target. After every step the measured angle (rad) and
  speed (rad/s) are written to the row for other systems (air) and hosts to read. Bodies a motor
  turns never sleep. This is the one place a placed thing is driven to move: a door closer, a
  valve or a ceiling fan is a joint and a motor here, and the systems that care read the row.
- **Inputs:** `Shake`; `DriveSwitch` (`sim_world_input_drive`): turn the motor on the named
  body on or off; `PlugSeat` (`sim_world_input_plug`): pull a plug or seat it.
- **Cables:** a scene's `cables` are power cords. Each runs from a point on an appliance through its
  `via` points to a seat point on a static socket. Links are laid evenly along that path and joined by
  ball joints, the first to the appliance; the plug (a placed prop) lies on the last stretch with its
  tip at the seat. A `FixedConstraint` holds the plug in the socket. The links weigh grams against an
  appliance of a kilogram or more, and the solver lets a chain with that mass ratio stretch, so a
  `DistanceConstraint` as long as the cord tethers the appliance to the plug and carries the pull.
  After each Jolt update, a seat whose impulse over the step exceeds `break_force_n` times the step
  length lets go: the constraint is disabled, not removed, so `SaveState` (which writes each
  constraint's enabled flag) keeps the hash, the snapshot and a clone in agreement. A `PlugSeat`
  input from a character within `reach_m` of the plug pulls it, or seats it if its tip is within
  `seat_m` of the seat point. Seating carries the plug: it turns kinematic and each step before
  the physics update moves toward the pose it was built with at `seat_speed_m_s`, turning to match,
  so the links and, through the tether, the appliance follow it as they would a hand. Within one
  step's travel it is set on that pose, made dynamic again and the seat enabled. Pulling it on the
  way lets it drop. Whether each plug is in is `WorldState::plugSeated` (resource `plug_seated`: 0
  out, 1 seated, 2 being carried in), which the power system reads. Jolt's state does not hold a
  body's motion type, so a clone makes each carried plug kinematic again from `plugSeated`.
- **Power:** a motor with `powered_by` runs only while `WorldState::powerSupply` (resource
  `power_supply`, written by the power system after this one) gave that placement a share above
  zero on the previous step; its torque limit is scaled by the share. Unplugged, the rotor coasts
  and the geared sweep stops with it.
- **Writes to the world:** the room shell and the placed props in the object table (in scene
  order, after the shell), and their poses after every step. Sets `WorldState::collision`: this
  system answers the world's raycast and capsule-sweep queries.
- **Step order:** phase 200, after characters, so a character's move this step is what the
  physics sees.
- **Determinism:** fixed step, one thread, bodies visited by our own index, query results picked
  by (fraction, object id) instead of collection order. The state hash is Jolt's `SaveState`,
  which includes velocities and the contact cache.
- **Only system that links Jolt.** Nothing else includes a Jolt header.
- **Curtains:** one Jolt soft body per panel, 17 columns by 6 rows. The top row has zero
  inverse mass. Before Jolt steps, free vertices sample the last completed air field. A flow
  of at least 0.01 m/s wakes the sheet. The world copies that field on clone and the system
  includes its sampled inputs in the hash when curtains exist. Jolt saves positions and
  velocities. A grip saves the selected vertex. Releasing it or trying to throw the anchored
  cloth lets it swing free. Rigid bodies can hit the sheet. Soft sheets do not collide with
  each other. `sim_world_curtain` returns a copy of all points in world metres.
- **Carrying:** `sim_world_input_grip` starts with a 2.5 m ray from the character's eyes.
  A static surface, another character, a cable plug or an already held body blocks pickup.
  The first eligible prop follows the aim at 0.78 m by changing velocity before Jolt steps.
  Contacts still apply. Stop sending commands to drop. Throw speed increases from 4 to 12 m/s
  over 60 charge steps. The snapshot and hash include actor, prop and charge.
- **Multiplayer:** each seat sends grip commands only for its character. The first valid
  pickup in input order wins. A `Shake` names its actor: a seat may send one for the character it controls,
  and one with `SIM_NO_OBJECT` (a world event) comes from the host only. A `DriveSwitch` from a
  character is accepted only for a motor with `switch.reach_m` and only while that character's
  centre is within reach of the driven body; one with `SIM_NO_OBJECT` comes from the host only and
  may switch any motor. Drive rows are hashed and copied on clone. Body state
  is simulated and never sent; the snapshot is the same Jolt `SaveState` bytes the hash covers,
  restored with `RestoreState`. Bodies are created in the same order on every machine, so object
  ids and Jolt body ids agree. A `PlugSeat` names its actor too: a seat sends one only for the
  character it controls, and the reach and seat distances are checked at step time on every
  machine, so an input that arrives after the plug moved out of reach changes nothing.
  `plug_seated` is hashed with the bodies and copied on clone.
- **Shake budget.** All actors share a maximum combined strength of 20 per step.
  An input above the remaining budget is refused without changing the queue.
  Compare `sim_world_system_hash(world, "rigid_bodies")` after stepping to isolate
  physics differences. The whole-world hash also covers unconsumed inputs.
- **C API:** `sim/rigid_bodies.h` (shake; drive switch and read; cables: `sim_world_cable_count`,
  `sim_world_cable`, `sim_world_input_plug`). Poses are read through the object functions in `sim/sim.h`.
