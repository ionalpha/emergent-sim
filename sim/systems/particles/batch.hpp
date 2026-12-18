#pragma once
#include "core/vec3.hpp"
#include <vector>

namespace sim
{
// Stable slot order, no per-particle allocation. Each material owns its integration policy.
struct ParticleBatch
{
    std::vector<Vec3> positions;
    std::vector<Vec3> velocities;
    std::vector<unsigned char> resting;

    explicit ParticleBatch(std::size_t count = 0)
        : positions(count), velocities(count), resting(count) {}

    template<class Integrator>
    void advance(Integrator integrate)
    {
        for (std::size_t i = 0; i < positions.size(); ++i)
            integrate(positions[i], velocities[i], resting[i]);
    }
};
} // namespace sim
