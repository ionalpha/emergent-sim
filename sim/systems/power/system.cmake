sim_system(
    NAME power
    PHASE 210
    OWNS power_supply
    SNAPSHOTS power_supply
    READS plug_seated
    ASPECTS power
    SOURCES power.cpp
    TESTS tests/power_tests.cpp)
