sim_system(
    NAME    rigid_bodies
    PHASE   200
    SOURCES rigid_bodies.cpp rigid_bodies.hpp
    LINK    Jolt
    TESTS   tests/rigid_bodies_tests.cpp)
