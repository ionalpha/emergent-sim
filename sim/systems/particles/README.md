# Particles

A dense batch stores positions, velocities and resting flags for equal mass dust parcels.
The dust aspect seeds the room once. A quarter-cell height map approximates prop tops with axis-aligned footprints. Rotating and overhanging shapes are approximate.
Each tick samples air_field, including the fan and walking wakes, and applies drag and settling. A wake above threshold lifts a resting parcel.
No direct inputs. The parcel count stays fixed. The height map is rebuilt before use.
- **Multiplayer:** All seats observe the same particles. No seat controls the drawing budget of another.
sim_particles_read copies a bounded prefix. dust_settled counts resting parcels. The host expands the prefix into one MultiMesh per room.

The counter carries one dust inventory per room. count is 1 to 100000 parcels. settle_m_s, lift_m_s and threshold_m_s are positive speeds up to 1, 3 and 5 m/s respectively. response is the fraction of the velocity gap closed per step in (0,1].
