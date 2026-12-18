#pragma once

#include <cstdint>

namespace sim
{
// The bytes the heater system keeps for a prop's `heater` block. Plain 4-byte fields with no
// padding: the scene hashes these bytes as they are.
struct HeaterAspect
{
    std::uint32_t warms;    // 0: air, 1: resting objects
    float powerW;           // W while on, > 0. Resting: W handed to each object resting on it
    float maxC;             // degrees Celsius, meaningful only when hasMaxC is 1
    std::uint32_t hasMaxC;  // 1: heat stops going in at maxC
    std::uint32_t switched; // 1: a character switches it and it starts off; 0: always on
    float reachM;           // m, switched only: farthest a character's centre may be from the heater's centre
    float contactM;         // m, resting only: how far above or below the top face a bottom face may be and still rest on it
};
static_assert(sizeof(HeaterAspect) == 28, "no padding");

constexpr std::uint32_t kHeaterWarmsAir = 0;
constexpr std::uint32_t kHeaterWarmsResting = 1;
} // namespace sim
