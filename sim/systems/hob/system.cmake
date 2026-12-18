sim_system(
    NAME hob
    PHASE 240
    OWNS hob_switch
    EMITS contact_heat
    AFTER rigid_bodies
    SOURCES hob.cpp
    TESTS tests/hob_tests.cpp)
