# The simulation library: engine-free C++20 behind a C API.
#
#   include/sim/   the whole public C API: sim.h for the world, <system>.h for each system that
#                  has inputs or state of its own, compute.h for hosts that run GPU kernels
#   core/          maths, hashing, grid indexing. No simulation meaning; depends on nothing here.
#   scene/         the scene description and the loader that builds it from content files.
#                  Depends on core/.
#   world/         the shared model: object table, inputs, collision query interface, step
#                  order, state hash, kernel dispatch. Depends on core/.
#   systems/<s>/   one aspect of the simulation each (heat, rigid_bodies, characters, ...).
#                  Depends on core/ and world/, never on another system.
#
# AGENTS.md describes the rules; tools/guards/check.py enforces the include direction.

find_program(SIM_SLANGC slangc HINTS "${SIM_SLANG_DIR}/bin" NO_DEFAULT_PATH REQUIRED)
set(SIM_SOURCE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
include("${PROJECT_SOURCE_DIR}/cmake/SimSystem.cmake")

add_library(sim_public INTERFACE)
target_include_directories(sim_public INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")

# Every directory under systems/ with a system.cmake is a system. No list to edit.
file(GLOB system_files CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/systems/*/system.cmake")
list(SORT system_files)
foreach(system_file IN LISTS system_files)
    include("${system_file}")
endforeach()

sim_generate_registries(registry_sources)
get_property(system_targets GLOBAL PROPERTY SIM_SYSTEM_TARGETS)
get_property(system_links GLOBAL PROPERTY SIM_SYSTEM_LINKS)

file(GLOB public_headers CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/include/sim/*.h")

add_library(sim STATIC
    ${public_headers}
    core/grid.hpp
    core/hash.hpp
    core/vec3.hpp
    scene/aspects.cpp
    scene/aspects.hpp
    scene/bundle.cpp
    scene/bundle.hpp
    scene/host_aspects.cpp
    scene/json.cpp
    scene/json.hpp
    scene/loader.cpp
    scene/reader.hpp
    scene/scene.hpp
    scene/scene_api.cpp
    world/inputs.hpp
    world/kernel_cpu.hpp
    world/kernel_registry.hpp
    world/kernel_registry.cpp
    world/objects.hpp
    world/pushes.hpp
    world/queries.hpp
    world/system.hpp
    world/world.hpp
    world/world.cpp
    ${registry_sources})
sim_target_defaults(sim)

# Only validated integer literals enter the compiler command line.
set(air_file "${PROJECT_SOURCE_DIR}/content/defaults/moisture.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${air_file}")
file(READ "${air_file}" air_defaults)
string(JSON air_count LENGTH "${air_defaults}")
string(JSON air_id GET "${air_defaults}" id)
if(NOT air_count EQUAL 10 OR NOT air_id STREQUAL "moisture_defaults")
    message(FATAL_ERROR "Expected moisture_defaults and nine settings in ${air_file}")
endif()
function(sim_air_default key low high)
    string(JSON type TYPE "${air_defaults}" "${key}")
    string(JSON value GET "${air_defaults}" "${key}")
    if(NOT type STREQUAL "NUMBER" OR NOT value MATCHES "^[0-9]+$" OR value LESS low OR value GREATER high)
        message(FATAL_ERROR "${air_file} ${key} must be an integer in ${low}..${high}")
    endif()
    string(TOUPPER "${key}" name)
    target_compile_definitions(sim PRIVATE "SIM_DEFAULT_${name}=${value}")
endfunction()
sim_air_default(latent_mj_per_mg 1 5000)
sim_air_default(absorb_permille 0 1000)
sim_air_default(exchange_divisor 2 1000)
sim_air_default(air_j_m3_k 100 5000)
sim_air_default(saturation_mg_m3_at_20c 1 100000)
sim_air_default(wipe_reach_mm 1 10000)
sim_air_default(boil_c 1 100)
sim_air_default(water_heat_j_kg_k 1000 10000)
sim_air_default(vessel_wall_w_m2_k 1 100000)
target_include_directories(sim PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sim PUBLIC sim_public ${system_targets} PRIVATE ${system_links})

if(SIM_BUILD_TESTS)
    add_library(sim_test_main STATIC "${PROJECT_SOURCE_DIR}/tests/support/doctest_main.cpp")
    target_link_libraries(sim_test_main PUBLIC doctest::doctest)
    target_include_directories(sim_test_main PUBLIC "${PROJECT_SOURCE_DIR}/tests")
    # Tests read the shipped content (content/) as a host would and hand the bytes to the library.
    target_compile_definitions(sim_test_main PUBLIC SIM_CONTENT_DIR="${PROJECT_SOURCE_DIR}/content")
    sim_add_system_tests()
endif()
