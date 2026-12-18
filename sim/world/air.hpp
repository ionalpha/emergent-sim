#pragma once

#include "core/vec3.hpp"
#include "sim/sim.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace sim
{
struct Jet
{
    Vec3 hub, axis;
    float speed; // m/s at the outlet
    float rotor; // rad/s, the rotor's measured speed
};

struct Wake
{
    Vec3 start, motion, half;
    float inverseLengthSquared;
};

// Rebuilt after poses settle. Consumers sample the same compact list in source order.
struct AirField
{
    std::vector<Jet> jets;
    std::vector<Wake> wakes;

    Vec3 sample(Vec3 point) const
    {
        Vec3 velocity{};
        for (const Jet& jet : jets)
        {
            const Vec3 p = point - jet.hub;
            const float along = dot(p, jet.axis);
            if (along <= 0.0f || along >= 2.0f)
                continue;
            const Vec3 radial = p - jet.axis * along;
            const float radius = 0.12f + 0.18f * along; // m
            const float weight = 1.0f - dot(radial, radial) / (radius * radius);
            if (weight > 0.0f)
            {
                const float decay = 1.0f - along * 0.5f;
                velocity += jet.axis * (jet.speed * weight * weight * decay * decay);
            }
        }
        for (const Wake& wake : wakes)
        {
            const Vec3 p = point - wake.start;
            const float t = std::clamp(dot(p, wake.motion) * wake.inverseLengthSquared, 0.0f, 1.0f);
            const Vec3 diff = p - wake.motion * t;
            const Vec3 gap{std::max(0.0f, std::abs(diff.x) - wake.half.x),
                           std::max(0.0f, std::abs(diff.y) - wake.half.y),
                           std::max(0.0f, std::abs(diff.z) - wake.half.z)};
            constexpr float reach = 0.35f; // m
            if (dot(gap, gap) >= reach * reach)
                continue;
            const float u = length(gap) / reach;
            velocity += wake.motion * ((1.0f - u * u * (3.0f - 2.0f * u)) / SIM_STEP_SECONDS);
        }
        return velocity;
    }
};
} // namespace sim
