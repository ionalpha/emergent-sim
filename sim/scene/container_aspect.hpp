#pragma once

#include <cstdint>

namespace sim::scene
{
// The bytes kept for a prop's `container` block. The moisture system owns the aspect and reads
// it; the bundle bridge reads the same bytes to describe a vessel to a world made from a bundle.
// Plain 4-byte fields with no padding: the scene hashes these bytes as they are.
struct ContainerAspect
{
    std::int32_t exposedAreaCm2;     // 0 uses the collision surface
    float capacityG;                  // g of liquid water it holds when full, > 0
    float contentsG;                  // g of liquid water in it at the start, 0..capacityG
    float openingAt[3];               // m, in the prop's frame: where it pours from; within its collision box
    float openingDir[3];              // unit vector in the prop's frame: the way it pours
    std::int32_t evaporationMgPerStep; // mg of surface evaporation the open water can lose per step; 0: none
};
static_assert(sizeof(ContainerAspect) == 40, "no padding");
} // namespace sim::scene
