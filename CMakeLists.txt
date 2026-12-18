cmake_minimum_required(VERSION 3.28)
project(SimulationGame LANGUAGES C CXX)

include(cmake/Versions.cmake)
include(FetchContent)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF) # no C++20 modules here; scanning only slows MSBuild down
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# One MSVC runtime for everything linked into the extension: the DLL runtime, which is godot-cpp's default.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")

set(SIM_DEPS_DIR "${CMAKE_SOURCE_DIR}/.deps" CACHE PATH "Toolchain downloaded by tools/bootstrap.cmake")
set(SIM_SLANG_DIR "${SIM_DEPS_DIR}/slang-${SIM_SLANG_VERSION}" CACHE PATH "Slang release directory")
set(SIM_GODOT_DIR "${SIM_DEPS_DIR}/godot-${SIM_GODOT_VERSION}" CACHE PATH "Godot editor directory")

option(SIM_BUILD_GODOT "Build the Godot host (GDExtension)" ON)
option(SIM_BUILD_HEADLESS "Build the headless host (console program, no engine)" ON)
option(SIM_BUILD_TESTS "Build the simulation tests" ON)
option(SIM_WARNINGS_AS_ERRORS "Treat warnings in our own code as errors (CI turns this on)" OFF)

# A tag can be moved to another commit. After fetching, check the checkout is the commit the tag
# pointed to when it was pinned in cmake/Versions.cmake.
function(sim_verify_commit name source_dir expected)
    find_package(Git QUIET REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${source_dir}" rev-parse HEAD
                    OUTPUT_VARIABLE actual OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE result)
    if(NOT result EQUAL 0 OR NOT actual STREQUAL expected)
        message(FATAL_ERROR "${name}: expected commit ${expected}, got '${actual}'. "
                            "The tag may have moved; check upstream before updating cmake/Versions.cmake.")
    endif()
endfunction()

# ---- Jolt Physics: rigid bodies, built cross-platform deterministic --------------------------
set(CROSS_PLATFORM_DETERMINISTIC ON CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
set(USE_AVX512 OFF CACHE BOOL "" FORCE)
FetchContent_Declare(JoltPhysics
    GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
    GIT_TAG        ${SIM_JOLT_TAG}
    GIT_SHALLOW    ON
    SOURCE_SUBDIR  Build
    SYSTEM)
FetchContent_MakeAvailable(JoltPhysics)
sim_verify_commit(JoltPhysics "${joltphysics_SOURCE_DIR}" ${SIM_JOLT_COMMIT})

if(SIM_BUILD_TESTS)
    enable_testing()
    set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
    set(DOCTEST_WITH_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(doctest
        GIT_REPOSITORY https://github.com/doctest/doctest.git
        GIT_TAG        ${SIM_DOCTEST_TAG}
        GIT_SHALLOW    ON
        SYSTEM)
    FetchContent_MakeAvailable(doctest)
    sim_verify_commit(doctest "${doctest_SOURCE_DIR}" ${SIM_DOCTEST_COMMIT})
    include("${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake")
endif()

add_subdirectory(sim)

if(SIM_BUILD_TESTS)
    add_subdirectory(tests)
endif()

if(SIM_BUILD_HEADLESS)
    add_subdirectory(hosts/headless)
endif()

if(SIM_BUILD_GODOT)
    set(GODOTCPP_API_VERSION ${SIM_GODOT_API_VERSION} CACHE STRING "" FORCE)
    set(GODOTCPP_TARGET "template_debug" CACHE STRING "" FORCE)
    FetchContent_Declare(godot-cpp
        GIT_REPOSITORY https://github.com/godotengine/godot-cpp.git
        GIT_TAG        ${SIM_GODOT_CPP_TAG}
        GIT_SHALLOW    ON
        SYSTEM)
    FetchContent_MakeAvailable(godot-cpp)
    sim_verify_commit(godot-cpp "${godot-cpp_SOURCE_DIR}" ${SIM_GODOT_CPP_COMMIT})
    add_subdirectory(hosts/godot/extension)
endif()
