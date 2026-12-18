# Tests of the world as a whole. Each system's own tests live beside it (sim/systems/<s>/tests)
# and are registered by sim_system().

add_executable(sim_world_tests world/world_tests.cpp world/scene_tests.cpp world/pure_scene_tests.cpp world/diagnostics.cpp)
sim_target_defaults(sim_world_tests)
target_compile_definitions(sim_world_tests PRIVATE SIM_TEST_CONTENT_DIR="${CMAKE_CURRENT_SOURCE_DIR}/content/pure_scene")
target_link_libraries(sim_world_tests PRIVATE sim sim_test_main)
doctest_discover_tests(sim_world_tests TEST_PREFIX "world." ADD_LABELS 1)

# The aspect registry and loader seen from C++, so a test can register an aspect of its own. The
# only tests that include sim/ headers; everything else goes through the C API.
add_executable(sim_aspect_tests world/aspect_tests.cpp)
sim_target_defaults(sim_aspect_tests)
target_include_directories(sim_aspect_tests PRIVATE "${PROJECT_SOURCE_DIR}/sim")
target_link_libraries(sim_aspect_tests PRIVATE sim sim_test_main)
doctest_discover_tests(sim_aspect_tests TEST_PREFIX "aspects." ADD_LABELS 1)

# Performance guards. `sim_costs` is the one target CI builds for them (docs/performance.md).
# Each test exits non-zero on failure; no output pattern decides the result.
add_executable(sim_costs world/costs.cpp)
sim_target_defaults(sim_costs)
target_link_libraries(sim_costs PRIVATE sim)
target_include_directories(sim_costs PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(sim_costs PRIVATE SIM_CONTENT_DIR="${PROJECT_SOURCE_DIR}/content")
add_test(NAME perf.work COMMAND sim_costs work)
add_test(NAME perf.ratio COMMAND sim_costs ratio)
set_tests_properties(perf.work perf.ratio PROPERTIES LABELS perf TIMEOUT 120)
# 77: the ratio test declines to run in an unoptimised build and CTest reports it as skipped.
set_tests_properties(perf.ratio PROPERTIES SKIP_RETURN_CODE 77)

# Repository guards (tools/guards): the include rules, determinism bans and layout rules.
find_package(Python3 3.8 COMPONENTS Interpreter)
if(Python3_FOUND)
    add_test(NAME guards.tree COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/guards/check.py")
    add_test(NAME guards.selftest COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tools/guards/test_check.py")
    set_tests_properties(guards.tree guards.selftest PROPERTIES LABELS guards TIMEOUT 60)
else()
    message(WARNING "Python 3 not found: guards are not registered with CTest")
endif()

# GPU parity runs inside Godot, on the same kernel compiled to SPIR-V. It needs a GPU and the
# extension built, so it is only registered when the Godot host is part of the build.
if(SIM_BUILD_GODOT)
    find_program(SIM_GODOT_EXE NAMES Godot_v${SIM_GODOT_VERSION}_win64_console.exe
                                      Godot_v${SIM_GODOT_VERSION}_linux.x86_64
                 HINTS "${SIM_GODOT_DIR}" NO_DEFAULT_PATH)
    if(SIM_GODOT_EXE)
        # Godot only loads an extension listed in .godot/extension_list.cfg, which the import
        # pass writes. Run it once as a fixture so a fresh checkout works.
        add_test(NAME godot.import
                 COMMAND "${CMAKE_COMMAND}" -DGODOT=${SIM_GODOT_EXE} -DPROJECT=${PROJECT_SOURCE_DIR}/hosts/godot
                         -P "${PROJECT_SOURCE_DIR}/tools/godot_import.cmake")
        set_tests_properties(godot.import PROPERTIES FIXTURES_SETUP godot_project TIMEOUT 300)

        # Exit code 77 means no compute device; CTest reports that as skipped, not passed.
        set(drivers vulkan)
        if(WIN32)
            list(APPEND drivers d3d12)
        endif()
        foreach(driver IN LISTS drivers)
            add_test(NAME godot.gpu_matches_cpu.${driver}
                     COMMAND "${SIM_GODOT_EXE}" --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                             --rendering-driver ${driver} --quit-after 600 res://tests/gpu_parity.tscn)
            set_tests_properties(godot.gpu_matches_cpu.${driver} PROPERTIES
                TIMEOUT 120 LABELS gpu FIXTURES_REQUIRED godot_project SKIP_RETURN_CODE 77
                FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|Cannot get class|GPU != CPU")
        endforeach()

        add_test(NAME godot.spill_replay
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --quit-after 10 res://spill.tscn -- --verify-spill)
        set_tests_properties(godot.spill_replay PROPERTIES TIMEOUT 60 FIXTURES_REQUIRED godot_project
            PASS_REGULAR_EXPRESSION "spill replay passed"
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:|instances were leaked")

        add_test(NAME godot.room_motion
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         -s res://tests/room_motion.gd)
        set_tests_properties(godot.room_motion PROPERTIES TIMEOUT 30 FIXTURES_REQUIRED godot_project
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.finishes
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         -s res://tests/finishes.gd)
        set_tests_properties(godot.finishes PROPERTIES TIMEOUT 30 FIXTURES_REQUIRED godot_project
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.pendant
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         -s res://tests/pendant.gd)
        set_tests_properties(godot.pendant PROPERTIES TIMEOUT 30 FIXTURES_REQUIRED godot_project
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.daylight
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         -s res://tests/daylight.gd)
        set_tests_properties(godot.daylight PROPERTIES TIMEOUT 30 FIXTURES_REQUIRED godot_project
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.lighting
                 COMMAND "${SIM_GODOT_EXE}" --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --resolution 1280x720 --disable-vsync -s res://tests/lighting.gd)
        set_tests_properties(godot.lighting PROPERTIES TIMEOUT 90 LABELS gpu FIXTURES_REQUIRED godot_project)

        add_test(NAME godot.pullback
                 COMMAND "${SIM_GODOT_EXE}" --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --resolution 1280x720 --disable-vsync -s res://tests/pullback.gd)
        set_tests_properties(godot.pullback PROPERTIES TIMEOUT 90 LABELS gpu FIXTURES_REQUIRED godot_project)

        add_test(NAME godot.reflections
                 COMMAND "${SIM_GODOT_EXE}" --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         -s res://tests/reflections.gd)
        set_tests_properties(godot.reflections PROPERTIES TIMEOUT 60 LABELS gpu FIXTURES_REQUIRED godot_project)

        add_test(NAME godot.grab
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --fixed-fps 60 --quit-after 600 -s res://tests/grab.gd)
        set_tests_properties(godot.grab PROPERTIES TIMEOUT 60 FIXTURES_REQUIRED godot_project
            PASS_REGULAR_EXPRESSION "grab controls passed"
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.curtain
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --fixed-fps 60 --quit-after 60 -s res://tests/curtain.gd)
        set_tests_properties(godot.curtain PROPERTIES TIMEOUT 60 FIXTURES_REQUIRED godot_project
            PASS_REGULAR_EXPRESSION "curtain mesh passed" FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.air
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --fixed-fps 60 --quit-after 1000 -s res://tests/air.gd)
        set_tests_properties(godot.air PROPERTIES TIMEOUT 60 FIXTURES_REQUIRED godot_project
            PASS_REGULAR_EXPRESSION "air response passed"
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:")

        add_test(NAME godot.causality
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --fixed-fps 60 --quit-after 600 res://tests/causality.tscn)
        set_tests_properties(godot.causality PROPERTIES
            TIMEOUT 120 FIXTURES_REQUIRED godot_project
            PASS_REGULAR_EXPRESSION "causality: ok"
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:|causality: FAILED")

        # The playable scene, headless, with the player on autopilot: walks, jumps, shakes the room
        # and switches first person -> third person -> ghost -> back, then prints a report and
        # quits. Catches scene and extension errors that only show when the game starts.
        add_test(NAME godot.main_scene_autopilot
                 COMMAND "${SIM_GODOT_EXE}" --headless --path "${PROJECT_SOURCE_DIR}/hosts/godot"
                         --fixed-fps 60 --quit-after 600 res://main.tscn -- --autopilot)
        set_tests_properties(godot.main_scene_autopilot PROPERTIES
            TIMEOUT 120 FIXTURES_REQUIRED godot_project
            PASS_REGULAR_EXPRESSION "autopilot: step [0-9]+, view first person, feet"
            FAIL_REGULAR_EXPRESSION "SCRIPT ERROR|ERROR:|Cannot get class|Parse Error")

        # The README showcase shot, played twice headless (no window): both runs must end in the same
        # state hash. Recording the GIF itself needs a rendering window and is not part of CTest.
        if(Python3_FOUND)
            add_test(NAME godot.showcase_shot_hash
                     COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/media/record_shot.py"
                             --hash-only --godot "${SIM_GODOT_EXE}")
            set_tests_properties(godot.showcase_shot_hash PROPERTIES
                TIMEOUT 180 FIXTURES_REQUIRED godot_project
                PASS_REGULAR_EXPRESSION "showcase: [0-9]+ steps, hash ([0-9a-f]+) then")
        endif()
    endif()
endif()

# Humid-air tables (sim/core/humid_tables.hpp) against PsychroLib. The probe prints what the real
# lookup code returns; the Python test compares it with PsychroLib from .deps/ and also checks the
# header matches the generator. Skipped (not passed) until cmake -P tools/bootstrap.cmake has
# fetched PsychroLib.
if(Python3_FOUND)
    add_executable(humid_probe "${PROJECT_SOURCE_DIR}/tools/humid/humid_probe.cpp")
    sim_target_defaults(humid_probe)
    target_include_directories(humid_probe PRIVATE "${PROJECT_SOURCE_DIR}/sim")
    add_test(NAME humid.oracle
             COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/humid/test_humid_tables.py"
                     $<TARGET_FILE:humid_probe>)
    add_test(NAME humid.table_current
             COMMAND Python3::Interpreter -I "${PROJECT_SOURCE_DIR}/tools/humid/gen_humid_tables.py" --check)
    set_tests_properties(humid.oracle humid.table_current PROPERTIES
        LABELS humid TIMEOUT 120 SKIP_RETURN_CODE 77)
endif()
