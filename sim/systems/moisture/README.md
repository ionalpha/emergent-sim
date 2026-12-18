# Moisture

## Fishless glass tank

Press L within reach to toggle a side leak. sim_tank_toggle queues this for the character or world. Spectators never send it. The aquarium aspect requires a single static container. height_mm (1..2000) and outlet_mm (1..height-1) specify liquid column and aperture. area_mm2 (1..1000) is effective outlet area. evaporation_interval_steps (1..3600) spaces whole-milligram surface exchange. exchange_steps (1..1000000) relaxes dissolved oxygen towards atmospheric equilibrium from initial_ug_l (0..30000). The sea-level approximation interpolates [NC State's table](https://haywood.ces.ncsu.edu/dissolvedoxygensaturationinfreshwater/) between 0 and 30 C. The gas reservoir is external.
Read tank_um, tank_pa, tank_open, tank_leak_mg (last step), tank_pool_mg and tank_oxygen_ug_l with sim_world_measure. Liquid and sensible heat move into a pooled store or the highest upward-facing vessel under the spout. Catch volume is limited to free capacity. The stream intersects the local top face, circular for a cylinder and rectangular for a box. A hit on the rim counts as entering the vessel. Other obstructions and tipping liquid out of vessels are outside this model.

For the room's axis-aligned aquarium, supply tap_x_mm (-2000..2000) and tap_z_mm (1..2000) from the tank centre, film_pitch_mm (1..200) and spread_steps (1..3600) together. Omit all four for the pooled model. Read tap_x_mm, tap_y_mm, tap_z_mm, film_pitch_mm, tank_hit_mm (height from floor), tank_caught_mg (last step) and floor_cells (wet count) through sim_world_measure.

sim_floor_read copies a 24 by 16 grid of milligrams in +X then +Z order. Excess lands at (12,1). Each spread step sends one eighth of each positive neighbour difference across that edge. Closed boundaries retain water. The grid describes the distribution of tank_pool_mg and shares its heat total. It cannot evaporate or exchange water with the tabletop experiment yet. The existing valve input retains its seat rules. Peers hash and restore the grid and catch readings with the aquarium. Pressure and efflux assume a level free surface. The static collision envelope does not admit submerged bodies.

- **Aspect:** owns `container` (`aspects.container` in a prop.json: capacity, starting contents, opening, evaporation). Fields and ranges are in [content/props/README.md](../../../content/props/README.md#container).

## Tabletop spill

The host can run an isolated dose alongside the room. It uses its own water budget.
It does not exchange water or heat with the room's air or props. See
[the two takes](../../../hosts/godot/README.md#spill-rescue).

- **State** includes controls, pending input, cup, one tick of falling water, tray, board, towel bands and photograph. Masses use mg. The step and the hash skip the experiment until the first accepted input.
- **Input** via `sim_world_spill` sets the tilt and places or lifts the tray and towel. The first event defines the dose and material limits. Ranges and units are in [moisture.h](../../include/sim/moisture.h).
- **Step** at phase 250 catches the preceding stream before releasing the next. The retained fraction decreases linearly with tilt. Each edge of the 32 by 12 board exchanges water according to the head difference. A lip resists flow in both directions. After contact, six bands share water across the towel. When no transfers remain, the calculation sleeps until another event.
- **Invariants** require cup, stream, catch, board, towel and print to sum to the initial dose. Grid and band totals are breakdowns of the board and towel amounts.
- **Multiplayer:** The session host sends at most one bench input per tick with `SIM_NO_OBJECT`. Snapshots copy the queued event and all reservoirs. Rendering only reads committed state.
- **C API** `sim_world_spill_read` copies the last state. It fails before the first step. A fresh world resets the bench.

## Room moisture

A room has a well-mixed air reservoir. Each prop can hold liquid according to its material. Set `capacity_mg` and `rate_mg_per_step` to make a prop exchange water. A film receives condensation and a wiping material can take it back.

- **State** includes air and prop energies in mJ, water and exports in mg, net boundary energy, and the previous grid mean. A native snapshot also preserves the last transfer counts for display.
- **Reads** include the scene, grid mean, object poses and the character requesting a wipe. This system owns all reservoir changes.
- **Input** through `sim_world_wipe` requests a wipe. Reach is measured between object centres. The nearest wiping prop can take existing film within reach, limited by free capacity.
- **Step** runs at phase 250. The grid mean drives changes in air energy. Each finite prop exchanges sensible heat with air in stable ID order. All vapour requests use the same starting water balance. Allocation is proportional to outstanding requests with integer remainders passed to the following IDs. Wipes and exports follow.
- **Invariants** hold in integer units. Water plus exported water stays constant. Energy plus exported energy minus net boundary input stays constant. Fixed surfaces exchange latent energy with the outside. The grid drives the reservoir model and is accounted separately.
- **Multiplayer:** a seat may request a wipe only for its own character. The session checks ownership. The world accepts a character ID and keeps the last wipe request of the step. The inspector sends no input. All machines simulate the same transfers.
- **C API** uses `sim_world_measure` with the keys below. A missing key returns `INT64_MIN`. Read after stepping.

| Keys | Meaning |
|---|---|
| `air_mg`, `towel_mg`, `glass_mg`, `holder:<id>` | Vapour, all wiping props, films or one prop |
| `water_mg`, `exported_mg` | Current room inventory and cumulative loss |
| `energy_mj`, `boundary_mj`, `exported_mj` | Room energy, signed external input and outgoing latent energy |
| `temperature_mc:<id>`, `air_mc` | Millidegrees Celsius |
| `evaporated_mg:<id>`, `boiling:<id>` | Vapour a vessel made on the last step; 1 while its water is held at the boiling point (also the step the last water went) |
| `water_mc:<id>` | Temperature of the water in a vessel, millidegrees; the minimum int64 when it is empty |
| `humidity_permille` | Vapour over what the air holds at its own temperature. Not capped: above 1000 the air holds more than it can |
| `evaporated_mg`, `condensed_mg`, `absorbed_mg`, `wiped_mg` | Amounts moved on the last step |

## Air settings

The [defaults](../../../content/defaults/moisture.json) are checked at configure time. A scene may override any of these integer fields in `air`. The simulation hashes the resolved values.

| Field | Range | Meaning |
|---|---|---|
| latent_mj_per_mg | 1 to 5000 | Latent energy per mg of vapour, in mJ |
| absorb_permille | 0 to 1000 | Porous absorption threshold in thousandths of saturation |
| exchange_divisor | 2 to 1000 | Divide the heat transfer by this value per tick |
| air_j_m3_k | 100 to 5000 | Air heat capacity in J per cubic metre per kelvin |
| saturation_mg_m3_at_20c | 1 to 100000 | Vapour capacity in mg per cubic metre at 20 C |
| wipe_reach_mm | 1 to 10000 | Maximum centre distance in mm |
| boil_c | 1 to 100 | Whole degrees C at which water in a vessel stops warming and turns to vapour |
| water_heat_j_kg_k | 1000 to 10000 | Specific heat of liquid water, J per kg per kelvin |
| vessel_wall_w_m2_k | 1 to 100000 | Heat a vessel's floor hands to its water, W per square metre per kelvin |

## Model limits

This is a qualitative model. Air heat capacity is 1,200 J per cubic metre per kelvin. Prop capacity uses geometric volume, density and specific heat. Each capacity is bounded to 1 through 10 billion mJ/K. Liquid mass does not change that capacity. A fixed surface uses `surface_c`, a free one starts at `initial_c` or ambient. Water phase changes transfer 2,400 mJ per mg. The saturation curve is the saturated-air table in `sim/core/humid_tables.hpp` (PsychroLib), bounded to 0 to 95 C (the table's last node) and scaled so `saturation_mg_m3_at_20c` is what 20 C holds; the default scales it to 10 g per cubic metre. Porous materials without wiping or film behavior can absorb above 80 percent saturation. These parameters are gameplay assumptions. The room has no local humidity gradients.

## Vessels and boiling

A prop with a `container` block is a vessel. It keeps its metal and its water apart: the metal has its own energy and temperature (`temperature_mc:<id>`), the water has its own (`water_mc:<id>`), and heat crosses the vessel's floor at the footprint area times `vessel_wall_w_m2_k` in exact integer steps, never more than half the gap in one step. The hob heats the metal, so the water lags it. The metal also trades heat with the room air through its outside area times the material's `air_coupling`.

Only the water is held at `boil_c`. Energy the water gains above that turns into vapour at the latent heat and goes to the room air with the sensible heat the steam carries; a remainder under 1 mg stays as stored energy and is counted. When the last water is gone the leftover energy returns to the metal, which then heats on. The measures `evaporated_mg:<id>` and `boiling:<id>` report the step. Energy the hob puts in is counted at the boundary, so `energy_mj - boundary_mj + exported_mj` stays constant through a full boil-off.

The spill board and the pan share one bounded store (`store.hpp`): `storeRoom`, `storeDraw` and `storeMove` decide how much a holder can take or give, and the spill cup's pour (limited by what its tilt retains and by the rate), the cloth and paper, and the pan's intake and release all go through them. Each keeps its own budget; the board's mass never mixes with the room's. Measured on the room's 250 g pan (`ctest -R moisture.boiling`, `experiments/boil_pan.json`): first boil at step 9089, dry at step 35642, peak room humidity 1011 permille; a hand calculation gives 151.5 s to boil and about 425 s to boil off against 151.5 s and about 442 s in the run.
