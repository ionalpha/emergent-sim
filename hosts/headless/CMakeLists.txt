# The headless host: a console program that links only the simulation library. If this builds and
# runs, nothing in sim/ needs an engine.

add_executable(sim_headless main.cpp)
sim_target_defaults(sim_headless)
target_link_libraries(sim_headless PRIVATE sim)
# Where to find content/ when --content is not given: the checkout this was built from.
target_compile_definitions(sim_headless PRIVATE SIM_CONTENT_DIR="${PROJECT_SOURCE_DIR}/content")

if(SIM_BUILD_TESTS)
    add_test(NAME headless.runs COMMAND sim_headless --steps 600)
    set_tests_properties(headless.runs PROPERTIES
        TIMEOUT 60
        PASS_REGULAR_EXPRESSION "headless: steps 600, objects [0-9]+, heat total -?[0-9]+, feet .*, hash [0-9a-f]+")
    add_test(NAME headless.rejects_unknown_scene COMMAND sim_headless --steps 1 --scene no_such_scene)
    set_tests_properties(headless.rejects_unknown_scene PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
    add_test(NAME headless.rejects_bad_arguments COMMAND sim_headless --steps nope)
    set_tests_properties(headless.rejects_bad_arguments PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
endif()
