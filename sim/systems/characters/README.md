# characters

Player bodies: upright capsules that walk, sprint, jump, stand on things and push loose objects.

- **State:** per character: velocity, facing, grounded flag, spawn point.
- **Reads from the world:** `CharacterMove` inputs addressed to each character; collision queries
  (`castCapsule`) to move and slide.
- **Writes to the world:** one capsule object per character, and its pose after every step.
- **Step order:** phase 150, before rigid_bodies. rigid_bodies then moves its kinematic mirror of
  the capsule to the new pose, which is what pushes crates.
- **Never includes the physics library.** Movement only asks the world where solid things are.
- **Determinism:** only `+ - * /` and `sqrt` on floats, no trig. Facing is stored as the yaw the
  input sent; the capsule is symmetric about Y, so its rotation in the object table stays identity.
- **Not here:** cameras. First person, third person and spectating are views in the host (`hosts/godot/`); the
  simulation never knows which one a player uses.
- **Multiplayer:** each character is driven by the one seat that controls it; a `CharacterMove`
  from any other seat is refused once seats exist. All state above is simulated and snapshotted.
  The host may draw its own player's character ahead of the step from the same inputs, for
  drawing only (see `docs/multiplayer.md`); the simulation never sees that prediction.
- **C API:** `sim/characters.h`.
