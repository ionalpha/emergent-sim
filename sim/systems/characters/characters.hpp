#pragma once

#include "core/vec3.hpp"
#include "sim/characters.h"
#include "world/system.hpp"

#include <vector>

namespace sim
{
// Player bodies: kinematic capsules moved by sweeping them through the world's collision queries
// (move and slide). They never touch the physics library. The rigid_bodies system sees each
// character in the object table and mirrors it as a kinematic body, which is how a character
// pushes crates and how a falling crate meets a character.
//
// Deterministic: only +, -, *, / and sqrt on floats, no trig, characters stepped in creation
// order, and collision answers that do not depend on query order.
class CharactersSystem final : public System
{
public:
    explicit CharactersSystem(SystemContext& context) : m_self(context.id) {}

    void step(WorldState& world) override;
    void hashState(Hasher& hasher) const override;
    bool restoreFrom(const System& source) override
    {
        m_characters = static_cast<const CharactersSystem&>(source).m_characters;
        return true;
    }

    SimObjectId add(WorldState& world, Vec3 feet);
    bool isCharacter(SimObjectId id) const { return find(id) != nullptr; }
    bool state(const WorldState& world, SimObjectId id, SimCharacterState& out) const;

private:
    struct Character
    {
        SimObjectId id = SIM_NO_OBJECT;
        std::size_t objectIndex = 0;
        Vec3 spawnCentre;
        Vec3 velocity;
        float yaw = 0.0f;
        bool grounded = false;
    };

    const Character* find(SimObjectId id) const;
    void stepOne(WorldState& world, Character& c, const SimCharacterInput& input);
    static void requestPush(WorldState& world, const Character& c, const QueryHit& hit);

    SystemId m_self;
    std::vector<Character> m_characters;
};
} // namespace sim
