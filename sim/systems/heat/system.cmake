sim_system(
    NAME    heat
    PHASE   100
    SOURCES heat.cpp heat.hpp heat_gpu.cpp
    KERNELS heat_diffuse=heatDiffuse
    OWNS      heat_field
    READS     heater_switch
    SNAPSHOTS heat_field
    TESTS   tests/heat_tests.cpp)
