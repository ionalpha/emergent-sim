sim_system(
    NAME particles
    PHASE 270
    OWNS particles
    READS air_field
    AFTER air
    ASPECTS dust
    SOURCES particles.cpp
    TESTS tests/particles_tests.cpp)
