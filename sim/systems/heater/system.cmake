sim_system(
    NAME heater
    PHASE 240
    OWNS heater_switch
    SNAPSHOTS heater_switch
    EMITS contact_heat
    AFTER rigid_bodies
    SOURCES heater.cpp heater.hpp
    TESTS tests/heater_tests.cpp)
