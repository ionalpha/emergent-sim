# The headless host: a console program that links only the simulation library. If this builds and
# runs, nothing in sim/ needs an engine.

# Replay, checkpoints and the experiment runner, shared by the program and its tests.
add_library(sim_headless_lib STATIC json.cpp replay.cpp experiment.cpp)
sim_target_defaults(sim_headless_lib)
target_include_directories(sim_headless_lib PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(sim_headless_lib PUBLIC sim)

add_executable(sim_headless main.cpp)
sim_target_defaults(sim_headless)
target_link_libraries(sim_headless PRIVATE sim_headless_lib)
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

    # Replay, checkpoint and experiment tests (tests/replay).
    add_executable(sim_replay_tests "${PROJECT_SOURCE_DIR}/tests/replay/replay_tests.cpp")
    sim_target_defaults(sim_replay_tests)
    target_link_libraries(sim_replay_tests PRIVATE sim_headless_lib sim_test_main)
    doctest_discover_tests(sim_replay_tests TEST_PREFIX "replay." ADD_LABELS 1)

    add_test(NAME headless.wipe
             COMMAND sim_headless --experiment "${PROJECT_SOURCE_DIR}/experiments/wipe.json"
                     --scene "${PROJECT_SOURCE_DIR}/content/scenes/water_room/bundle.json")
    set_tests_properties(headless.wipe PROPERTIES TIMEOUT 60)

    add_test(NAME headless.boil_pan
             COMMAND sim_headless --experiment "${PROJECT_SOURCE_DIR}/experiments/boil_pan.json"
                     --content "${PROJECT_SOURCE_DIR}/content" --scene room)
    set_tests_properties(headless.boil_pan PROPERTIES TIMEOUT 120)

    # Command line behaviour. The experiment runs on the built-in room unless a scene file exists.
    set(experiment_file "${PROJECT_SOURCE_DIR}/experiments/room.json")
    set(scene_file "${PROJECT_SOURCE_DIR}/content/scenes/water_room/bundle.json")
    if(EXISTS "${experiment_file}" AND EXISTS "${scene_file}")
        add_test(NAME headless.experiment_room
                 COMMAND sim_headless --experiment "${experiment_file}" --scene "${scene_file}")
        set_tests_properties(headless.experiment_room PROPERTIES
            TIMEOUT 120 PASS_REGULAR_EXPRESSION "\"verdict\":\"pass\"")
    endif()
    add_test(NAME headless.experiment_missing_file
             COMMAND sim_headless --experiment "${PROJECT_SOURCE_DIR}/experiments/does_not_exist.json")
    set_tests_properties(headless.experiment_missing_file PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
    add_test(NAME headless.experiment_with_steps_is_usage_error
             COMMAND sim_headless --experiment "${PROJECT_SOURCE_DIR}/experiments/room.json" --steps 5)
    set_tests_properties(headless.experiment_with_steps_is_usage_error PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
    add_test(NAME headless.experiment_with_steps_content_is_usage_error
             COMMAND sim_headless --experiment "${PROJECT_SOURCE_DIR}/experiments/room.json" --content "${PROJECT_SOURCE_DIR}/content")
    set_tests_properties(headless.experiment_with_steps_content_is_usage_error PROPERTIES WILL_FAIL TRUE TIMEOUT 10)
endif()
