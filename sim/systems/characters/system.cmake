sim_system(
    NAME    characters
    PHASE   150
    SOURCES characters.cpp characters.hpp
    READS   heat_field
    EMITS   pushes
    TESTS   tests/characters_tests.cpp)
