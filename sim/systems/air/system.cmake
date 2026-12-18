sim_system(
    NAME air
    PHASE 260
    OWNS air_field
    SNAPSHOTS air_field
    READS drives
    AFTER rigid_bodies
    ASPECTS fan
    SOURCES air.cpp
    TESTS tests/air_tests.cpp)
