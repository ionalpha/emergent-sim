sim_system(
    NAME    rigid_bodies
    PHASE   200
    ASPECTS body
    SOURCES rigid_bodies.cpp rigid_bodies.hpp aspects.cpp
    LINK    Jolt
    CONSUMES pushes
    TESTS   tests/rigid_bodies_tests.cpp)
