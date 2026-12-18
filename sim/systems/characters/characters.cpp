#include "characters.hpp"

#include "world/world.hpp"

#include <algorithm>
#include <cmath>

namespace sim
{
namespace
{
constexpr float kRadius = SIM_CHARACTER_RADIUS;
constexpr float kHalfHeight = 0.5f * SIM_CHARACTER_HEIGHT - SIM_CHARACTER_RADIUS; // cylinder part
constexpr float kCentreAboveFeet = 0.5f * SIM_CHARACTER_HEIGHT;

constexpr float kWalkSpeed = 2.5f;    // m/s
constexpr float kSprintSpeed = 4.5f;  // m/s
constexpr float kGroundAccel = 30.0f; // m/s^2 toward the wished velocity
constexpr float kAirAccel = 5.0f;
constexpr float kJumpSpeed = 4.2f;    // about 0.9 m of rise
constexpr float kGravity = 9.81f;
constexpr float kSkin = 0.01f;        // gap kept from surfaces so the next sweep starts clear
constexpr float kMinGroundNormalY = 0.7f; // steeper than about 45 degrees is a wall
constexpr int kSlideIterations = 4;
constexpr float kRespawnBelowY = -10.0f;
constexpr float kMass = 75.0f;        // kg, for pushing loose objects

Vec3 toward(Vec3 from, Vec3 to, float maxDelta)
{
    const Vec3 d = to - from;
    const float len = length(d);
    if (len <= maxDelta || len == 0.0f)
        return to;
    return from + d * (maxDelta / len);
}
} // namespace

const CharactersSystem::Character* CharactersSystem::find(SimObjectId id) const
{
    for (const Character& c : m_characters)
        if (c.id == id)
            return &c;
    return nullptr;
}

SimObjectId CharactersSystem::add(WorldState& world, Vec3 feet)
{
    Character c;
    c.spawnCentre = feet + Vec3{0.0f, kCentreAboveFeet, 0.0f};
    c.id = world.objects.add(m_self, SIM_OBJECT_CHARACTER, SIM_SHAPE_CAPSULE, {kRadius, kHalfHeight, 0.0f}, false,
                             c.spawnCentre, Quat{});
    c.objectIndex = world.objects.size() - 1;
    m_characters.push_back(c);
    return c.id;
}

void CharactersSystem::step(WorldState& world)
{
    for (Character& c : m_characters)
    {
        SimCharacterInput input{};
        input.yaw = c.yaw; // no input this step: keep facing
        for (const Input& in : world.inputs.pending())
        {
            if (in.kind != InputKind::CharacterMove || in.actor != c.id)
                continue;
            input.move_x = in.values[0];
            input.move_z = in.values[1];
            input.yaw = in.values[2];
            input.flags = in.flags;
        }
        stepOne(world, c, input);
    }
}

void CharactersSystem::stepOne(WorldState& world, Character& c, const SimCharacterInput& input)
{
    const float dt = SIM_STEP_SECONDS;
    c.yaw = input.yaw;

    // Horizontal: accelerate toward the wished velocity, quickly on the ground, a little in the air.
    const float speed = (input.flags & SIM_MOVE_SPRINT) ? kSprintSpeed : kWalkSpeed;
    const Vec3 wish{input.move_x * speed, 0.0f, input.move_z * speed};
    const Vec3 flat{c.velocity.x, 0.0f, c.velocity.z};
    const Vec3 newFlat = toward(flat, wish, (c.grounded ? kGroundAccel : kAirAccel) * dt);
    c.velocity.x = newFlat.x;
    c.velocity.z = newFlat.z;

    if (c.grounded && (input.flags & SIM_MOVE_JUMP))
        c.velocity.y = kJumpSpeed;
    c.velocity.y -= kGravity * dt;

    // Move and slide: sweep, stop short of the first blocking contact, drop the part of the
    // motion and velocity that points into it, and sweep the rest.
    Vec3 centre = world.objects[c.objectIndex].position;
    Vec3 remaining = c.velocity * dt;
    c.grounded = false;
    for (int i = 0; i < kSlideIterations; ++i)
    {
        const float len = length(remaining);
        if (len < 1e-6f)
            break;
        QueryHit hit;
        if (!world.collision || !world.collision->castCapsule(centre, kRadius, kHalfHeight, remaining, c.id, hit))
        {
            centre += remaining;
            break;
        }
        const float travel = std::max(0.0f, hit.fraction * len - kSkin);
        centre += remaining * (travel / len);
        remaining = remaining * (1.0f - hit.fraction);
        const Vec3 n = hit.normal;
        requestPush(world, c, hit);
        remaining -= n * dot(remaining, n);
        const float into = dot(c.velocity, n);
        if (into < 0.0f)
            c.velocity -= n * into;
        if (n.y >= kMinGroundNormalY)
            c.grounded = true;
    }

    // Out of the world (a hole, or no collision system built): put the character back.
    if (centre.y < kRespawnBelowY)
    {
        centre = c.spawnCentre;
        c.velocity = {};
    }
    world.objects.setPose(m_self, c.objectIndex, centre, Quat{});
}

// Walking into a loose object shoves it along the floor, away from the character, at the speed
// the character was moving into it. Standing on it or brushing past pushes nothing.
void CharactersSystem::requestPush(WorldState& world, const Character& c, const QueryHit& hit)
{
    const Object* target = world.objects.find(hit.object);
    if (!target || target->isStatic)
        return;
    Vec3 dir{-hit.normal.x, 0.0f, -hit.normal.z};
    const float len = length(dir);
    if (len < 0.2f)
        return;
    dir = dir * (1.0f / len);
    const float speed = dot(Vec3{c.velocity.x, 0.0f, c.velocity.z}, dir);
    if (speed <= 0.0f)
        return;
    Push p;
    p.object = hit.object;
    p.by = c.id;
    p.point = hit.position;
    p.direction = dir;
    p.speed = speed;
    p.pusherMass = kMass;
    world.pushes.push(p);
}

void CharactersSystem::hashState(Hasher& hasher) const
{
    hasher.value(static_cast<std::uint64_t>(m_characters.size()));
    for (const Character& c : m_characters)
    {
        hasher.value(c.id);
        hasher.value(static_cast<std::uint64_t>(c.objectIndex));
        hasher.value(c.spawnCentre);
        hasher.value(c.velocity);
        hasher.value(c.yaw);
        hasher.value(c.grounded);
    }
}

bool CharactersSystem::state(const WorldState& world, SimObjectId id, SimCharacterState& out) const
{
    const Character* c = find(id);
    if (!c)
        return false;
    const Vec3 centre = world.objects[c->objectIndex].position;
    out.feet[0] = centre.x;
    out.feet[1] = centre.y - kCentreAboveFeet;
    out.feet[2] = centre.z;
    out.velocity[0] = c->velocity.x;
    out.velocity[1] = c->velocity.y;
    out.velocity[2] = c->velocity.z;
    out.yaw = c->yaw;
    out.grounded = c->grounded ? 1 : 0;
    return true;
}

std::unique_ptr<System> createSystem_characters(SystemContext& context)
{
    return std::make_unique<CharactersSystem>(context);
}
} // namespace sim

extern "C" {

SimObjectId sim_world_add_character(SimWorld* world, const float feet[3])
{
    auto* chars = sim::findWritableSystem<sim::CharactersSystem>(world);
    if (!chars || !feet)
        return SIM_NO_OBJECT;
    const sim::Vec3 at{feet[0], feet[1], feet[2]};
    if (!sim::isFinite(at))
        return SIM_NO_OBJECT;
    return chars->add(world->state, at);
}

int32_t sim_world_input_character(SimWorld* world, SimObjectId character, const SimCharacterInput* input)
{
    auto* chars = sim::findWritableSystem<sim::CharactersSystem>(world);
    if (!chars || !input || !chars->isCharacter(character))
        return 0;
    if (!std::isfinite(input->move_x) || !std::isfinite(input->move_z) || !std::isfinite(input->yaw))
        return 0;
    if ((input->flags & ~(SIM_MOVE_JUMP | SIM_MOVE_SPRINT)) != 0)
        return 0;
    float x = input->move_x;
    float z = input->move_z;
    const float len2 = x * x + z * z;
    if (len2 > 1.0f)
    {
        const float len = std::sqrt(len2);
        x /= len;
        z /= len;
    }
    sim::Input in;
    in.actor = character;
    in.kind = sim::InputKind::CharacterMove;
    in.flags = input->flags;
    in.values[0] = x;
    in.values[1] = z;
    in.values[2] = input->yaw;
    world->state.inputs.push(in);
    return 1;
}

int32_t sim_world_character_state(const SimWorld* world, SimObjectId character, SimCharacterState* out_state)
{
    const auto* chars = sim::findSystem<sim::CharactersSystem>(world);
    SimCharacterState s{};
    if (!chars || !out_state || !chars->state(world->state, character, s))
        return 0;
    *out_state = s;
    return 1;
}

} // extern "C"
