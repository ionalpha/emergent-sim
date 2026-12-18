# Moisture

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

## Model limits

This is a qualitative model. Air heat capacity is 1,200 J per cubic metre per kelvin. Prop capacity uses geometric volume, density and specific heat. Each capacity is bounded to 1 through 10 billion mJ/K. Liquid mass does not change that capacity. A fixed surface uses `surface_c`, a free one starts at `initial_c` or ambient. Water phase changes transfer 2,400 mJ per mg. The saturation curve is linear between 0 and 100 C and reaches 10 g per cubic metre at 20 C. Porous materials without wiping or film behavior can absorb above 80 percent saturation. These parameters are gameplay assumptions. The room has no local humidity gradients.
