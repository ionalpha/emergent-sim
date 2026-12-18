# Hob

A cooking hob: a static prop that a character switches on and off. While it is on, every loose box resting on its top face is warmed through contact. Water, boiling and steam are not here.

- **State** is one on/off flag per placed hob. Power, surface limit, reach and contact distance are scene data (the prop's `hob` block, see `content/props/README.md`).
- **Reads** the object table (where the hob, the characters and the loose boxes are) and the placed ids. **Writes** nothing to the object table.
- **Inputs:** `InputKind::HobSwitch`, made by `sim_world_input_hob(world, actor, hob, on)`. The actor must be a character, the target a hob and `on` 0 or 1; anything else is refused and queues nothing. At step time a character farther than the hob's `reach_m` from its centre changes nothing. Of several switches for one hob in a step, the last counts.
- **Step** runs at phase 240, after rigid bodies and before moisture. It applies the queued switches in order, then for each hob that is on it finds every non-static box (not a character) whose centre lies inside the hob's footprint and whose bottom face is within `contact_m` of the hob's top face. For each it leaves `power_w / 60` joules in the `contact_heat` queue (millijoules, whole). Hobs are not rotated: the footprint is the box's x and z extents.
- **Heat lands** in moisture, which owns the pan's temperature: it adds the energy to the body and books it as boundary input, so room energy less boundary input stays constant. It never warms a body past the hob's `max_c`; a body at the limit takes nothing, and a body hotter than the limit is left alone.
- **Invariants:** an off hob emits nothing; the queue is empty between steps; a world with no hob hashes exactly as it did before this system existed.
- **Multiplayer:** a seat may switch a hob only through its own character; the session checks that the actor belongs to the seat. Reach is decided in the step, so every machine agrees. A joiner needs nothing beyond the snapshot: the flags are in the state hash and the snapshot. The queue is derived within a step and never sent. The host draws the glow of a hob that is on from `sim_world_hob_state`.
- **C API** is `sim/hob.h`: `sim_world_input_hob` and `sim_world_hob_state`.
