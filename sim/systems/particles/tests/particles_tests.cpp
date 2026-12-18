#include "sim/particles.h"
#include "support/content.hpp"
#include "support/world.hpp"
#include <doctest/doctest.h>
#include <vector>

TEST_CASE("dust settles, keeps its inventory and replays independently of the drawing budget")
{
    simtest::World room(simtest::roomDesc());
    auto* w = room.ptr;
    const int n = sim_particles_read(w, nullptr, 0);
    REQUIRE(n > 0);
    std::vector<float> initial(4 * n);
    REQUIRE(sim_particles_read(w, initial.data(), n) == n);
    float small[5]{0, 0, 0, 0, -1};
    CHECK(sim_particles_read(w, small, 1) == 1);
    CHECK(small[4] == -1);
    CHECK(sim_particles_read(w, small, -1) == 0);
    sim_world_step(w);
    auto* copy = sim_world_clone(w);
    REQUIRE(copy);
    std::vector<float> data(4 * n);
    for (int i = 0; i < 300; ++i)
    {
        sim_world_step(w);
        sim_world_step(copy);
        CHECK(sim_particles_read(w, data.data(), n) == n);
    }
    int landed = 0, lifted = 0;
    for (int i = 3; i < 4 * n; i += 4)
    {
        landed += initial[i] < data[i];
        lifted += initial[i] > data[i];
    }
    CHECK(landed > 0);
    CHECK(lifted > 0);
    CHECK(sim_world_state_hash(w) == sim_world_state_hash(copy));
    sim_world_destroy(copy);
}
