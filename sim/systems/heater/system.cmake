sim_system(
    NAME heater
    PHASE 240
    OWNS heater_switch
    SNAPSHOTS heater_switch
    EMITS contact_heat
    AFTER rigid_bodies
    ASPECTS heater
    SOURCES heater.cpp heater.hpp aspects.cpp heater_aspect.hpp
    TESTS tests/heater_tests.cpp)
