# Room air

The air system computes local velocity in m/s from fans and swept bodies.
It reuses two source lists in WorldState. It reads object poses and the drive
table after physics and publishes air_field for sampling. No grid is allocated.

The fan aspect sits on a rotor prop (fields in content/props/README.md). The
air system does not move anything: rigid_bodies turns the rotor with a hinge
motor from the scene's joints, and air reads where the rotor is and how fast
it turns. The jet blows from the rotor's centre along its outlet, rotated by the
rotor's pose, at speed_m_s scaled by the measured rotor speed over rated_rad_s.
A fan whose rotor no motor turns is refused when the world is created. There
are no inputs here; switching the motor is a rigid_bodies input.

The jet widens and falls to zero at two metres. Swept boxes contribute velocity within 35 cm of their path.
Both lists are derived, copied on clone for immediate reads and rebuilt before
the next read. Scene bytes and step count are already hashed. No pressure,
obstruction or combustion model is implied.

- **Multiplayer:** No seat sends an input to this system. The snapshot supplies
  poses, the drive table and scene. Hosts draw the blades, flame, smoke and haze locally.

Use sim_air_fan and sim_air_wake to enumerate the sources and sim_air_sample
to read their combined velocity. See sim/air.h for units and failure behavior.
