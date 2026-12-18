sim_system(
    NAME    rigid_bodies
    PHASE   200
    ASPECTS body
    SOURCES rigid_bodies.cpp rigid_bodies.hpp aspects.cpp
    LINK    Jolt
    OWNS    drives plug_seated
    READS   power_supply air_field
    CONSUMES pushes
    TESTS   tests/rigid_bodies_tests.cpp tests/drive_tests.cpp)
