// sim_headless: runs the simulation with no engine at all, then prints the state hash.
//
// It exists to prove that the simulation library stands on its own: it links only `sim`, and CI
// builds and runs it on every platform. It drives the world with a fixed script (walk, jump,
// shake). Recorded input files and the replay mode replace the script when they exist.
//
//   sim_headless [--steps N]      N defaults to 600 (ten seconds)

#include "sim/characters.h"
#include "sim/heat.h"
#include "sim/rigid_bodies.h"
#include "sim/sim.h"

#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace
{
SimCharacterInput scriptedInput(uint64_t step)
{
    SimCharacterInput in{};
    if (step < 120)
        in.move_z = -1.0f; // walk towards the back wall
    else if (step < 240)
        in.move_x = 1.0f;
    if (step == 60 || step == 300)
        in.flags |= SIM_MOVE_JUMP;
    if (step >= 180 && step < 240)
        in.flags |= SIM_MOVE_SPRINT;
    return in;
}

bool parseSteps(int argc, char** argv, long& steps)
{
    for (int i = 1; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--steps") == 0 && i + 1 < argc)
        {
            char* end = nullptr;
            steps = std::strtol(argv[++i], &end, 10);
            if (!end || *end != '\0' || steps < 0 || steps > 10'000'000)
                return false;
        }
        else
        {
            return false;
        }
    }
    return true;
}
} // namespace

int main(int argc, char** argv)
{
    long steps = 600;
    if (!parseSteps(argc, argv, steps))
    {
        std::fprintf(stderr, "usage: sim_headless [--steps N]   (0 <= N <= 10000000)\n");
        return 2;
    }

    const SimWorldDesc desc = sim_default_room_desc();
    SimWorld* world = sim_world_create(&desc);
    if (!world)
    {
        std::fprintf(stderr, "sim_headless: sim_world_create failed\n");
        return 1;
    }

    const float feet[3] = {2.0f, 0.0f, 2.0f};
    const SimObjectId player = sim_world_add_character(world, feet);
    if (player == SIM_NO_OBJECT)
    {
        std::fprintf(stderr, "sim_headless: could not add the character\n");
        sim_world_destroy(world);
        return 1;
    }

    for (long i = 0; i < steps; ++i)
    {
        const uint64_t step = sim_world_step_count(world);
        const SimCharacterInput in = scriptedInput(step);
        sim_world_input_character(world, player, &in);
        if (step == 200)
            sim_world_input_shake(world, player, 6.0f);
        sim_world_step(world);
    }

    SimCharacterState state{};
    sim_world_character_state(world, player, &state);
    std::printf("headless: steps %" PRIu64 ", objects %d, heat total %" PRId64 ", feet %.3f %.3f %.3f, hash %016" PRIx64 "\n",
                sim_world_step_count(world), sim_world_object_count(world), sim_world_heat_total(world),
                static_cast<double>(state.feet[0]), static_cast<double>(state.feet[1]),
                static_cast<double>(state.feet[2]), sim_world_state_hash(world));
    sim_world_destroy(world);
    return 0;
}
