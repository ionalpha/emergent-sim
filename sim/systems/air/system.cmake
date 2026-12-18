sim_system(
    NAME air
    PHASE 260
    OWNS air_field
    AFTER rigid_bodies
    ASPECTS behavior
    SOURCES air.cpp
    TESTS tests/air_tests.cpp)
