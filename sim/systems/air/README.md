# Room air

The air system computes local velocity in m/s from mounted fans and swept bodies.
It keeps static mounts and reuses two source lists in WorldState. It reads object
poses after physics and publishes air_field for sampling. No grid is allocated.

The behavior aspect accepts oscillating_fan on a static mount. hub_m is local
to the mount, speed_m_s sets outlet speed, sweep_slope is the tangent of the
half angle around local negative X, and period_steps and rotor_steps count
steps per sweep cycle and revolution. There are no runtime inputs.

The step clock drives eased reversals. The jet widens and falls to zero at
two metres. Swept boxes contribute velocity within 35 cm of their path.
Both lists are derived, copied on clone for immediate reads and rebuilt before
the next read. Scene bytes and step count are already hashed. No pressure,
obstruction or combustion model is implied.

- **Multiplayer:** No seat sends an input. The snapshot supplies poses, clock
  and scene. Hosts draw the blades, flame, smoke and haze locally.

Use sim_air_fan and sim_air_wake to enumerate the sources and sim_air_sample
to read their combined velocity. See sim/air.h for units and failure behavior.
