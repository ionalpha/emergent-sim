sim_system(
    NAME moisture
    PHASE 250
    OWNS moisture
    READS heat_field
    CONSUMES contact_heat
    AFTER rigid_bodies heat
    ASPECTS container aquarium
    SOURCES moisture.cpp aspects.cpp
    TESTS tests/moisture_tests.cpp tests/boil_tests.cpp tests/tank_tests.cpp)
