# sim_system(): declares one simulation system. Called from sim/systems/<name>/system.cmake.
#
#   sim_system(
#       NAME     heat                      # must equal the directory name
#       PHASE    100                       # step order, 0..9999; ties run in name order
#       SOURCES  heat.cpp ...              # relative to the system directory
#       KERNELS  heat_diffuse=heatDiffuse  # <kernel file stem>=<entry point>; stem starts with <name>_
#       LINK     Jolt                      # third-party targets only this system may use
#       TESTS    tests/heat_tests.cpp      # doctest sources; CTest names them <name>.<test case>
#       OWNS     heat_field                # resources only this system writes (one writer each)
#       READS    ...                       # resources another system owns; see docs/contracts.md
#       SNAPSHOTS heat_field               # the owner publishes the start-of-step value to readers
#       EMITS    pushes                    # per-step queues this system fills (the world clears them)
#       CONSUMES pushes                    # queues this system drains
#       AFTER    heat                      # systems that must have a lower PHASE
#       ASPECTS  heater)                   # prop.json aspects this system owns; see content/props/README.md
#
# The contract keywords are optional and checked as one graph by tools/guards/contracts.py: at
# configure time (sim_generate_registries) and in the guards. See docs/contracts.md.
#
# Nothing else in the repository lists systems or kernels. sim/CMakeLists.txt finds every
# system.cmake, and sim_generate_registries() writes the system and kernel tables from what
# the systems declared. Adding a system is adding a directory.

set(SIM_GENERATED_DIR "${CMAKE_BINARY_DIR}/sim_generated")
file(MAKE_DIRECTORY "${SIM_GENERATED_DIR}")

function(sim_target_defaults target)
    target_compile_features(${target} PRIVATE cxx_std_20)
    if(MSVC)
        # Float code must give the same bits on every machine. MSVC's /fp:precise does not fuse
        # multiply-adds unless /fp:contract is also given, so it is enough on its own.
        target_compile_options(${target} PRIVATE /W4 /permissive- /fp:precise)
        if(SIM_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -ffp-contract=off)
        if(SIM_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()
endfunction()

function(sim_add_kernel system kernel entry out_sources)
    set(src "${CMAKE_CURRENT_LIST_DIR}/kernels/${kernel}.slang")
    if(NOT EXISTS "${src}")
        message(FATAL_ERROR "system ${system}: kernel source ${src} does not exist")
    endif()
    set(gen "${SIM_GENERATED_DIR}/${system}")
    file(MAKE_DIRECTORY "${gen}")
    set(cpu_out "${gen}/${kernel}.cpu.cpp")
    set(spv_out "${gen}/${kernel}.spv")
    set(spv_cpp "${gen}/${kernel}.spv.cpp")

    add_custom_command(
        OUTPUT "${cpu_out}"
        COMMAND "${SIM_SLANGC}" "${src}" -entry ${entry} -stage compute -target cpp -o "${cpu_out}"
        DEPENDS "${src}"
        COMMENT "Slang: ${kernel} -> C++ (CPU backend)"
        VERBATIM)
    add_custom_command(
        OUTPUT "${spv_out}"
        COMMAND "${SIM_SLANGC}" "${src}" -entry ${entry} -stage compute -target spirv -o "${spv_out}"
        DEPENDS "${src}"
        COMMENT "Slang: ${kernel} -> SPIR-V (GPU backend)"
        VERBATIM)
    add_custom_command(
        OUTPUT "${spv_cpp}"
        COMMAND "${CMAKE_COMMAND}" -DINPUT=${spv_out} -DOUTPUT=${spv_cpp} -DSYMBOL=sim_spirv_${kernel}
                -P "${PROJECT_SOURCE_DIR}/cmake/EmbedFile.cmake"
        DEPENDS "${spv_out}" "${PROJECT_SOURCE_DIR}/cmake/EmbedFile.cmake"
        COMMENT "Embedding ${kernel}.spv"
        VERBATIM)
    # Generated code: the prelude export macro is for shared libraries, and its warnings are not ours.
    set_source_files_properties("${cpu_out}" PROPERTIES
        COMPILE_DEFINITIONS "SLANG_PRELUDE_SHARED_LIB_EXPORT="
        COMPILE_OPTIONS "$<IF:$<CXX_COMPILER_ID:MSVC>,/W0,-w>")
    set(${out_sources} "${cpu_out};${spv_cpp}" PARENT_SCOPE)
endfunction()

function(sim_system)
    cmake_parse_arguments(S "" "NAME;PHASE" "SOURCES;KERNELS;LINK;TESTS;OWNS;READS;SNAPSHOTS;EMITS;CONSUMES;AFTER;ASPECTS" ${ARGN})
    get_filename_component(dir_name "${CMAKE_CURRENT_LIST_DIR}" NAME)
    if(NOT S_NAME STREQUAL dir_name)
        message(FATAL_ERROR "sim_system NAME '${S_NAME}' must equal its directory name '${dir_name}'")
    endif()
    if(NOT S_NAME MATCHES "^[a-z][a-z0-9_]*$")
        message(FATAL_ERROR "sim_system NAME '${S_NAME}' must be lower_snake_case")
    endif()
    if(NOT S_PHASE MATCHES "^[0-9]+$" OR S_PHASE GREATER 9999)
        message(FATAL_ERROR "system ${S_NAME}: PHASE must be an integer 0..9999")
    endif()
    if(NOT EXISTS "${CMAKE_CURRENT_LIST_DIR}/README.md")
        message(FATAL_ERROR "system ${S_NAME}: README.md is missing (see AGENTS.md, Systems)")
    endif()
    if(EXISTS "${CMAKE_CURRENT_LIST_DIR}/include")
        message(FATAL_ERROR "system ${S_NAME}: public headers go in sim/include/sim/${S_NAME}.h, not in the system directory")
    endif()
    if(NOT S_TESTS)
        message(FATAL_ERROR "system ${S_NAME}: declares no TESTS; every system ships tests")
    endif()

    foreach(key OWNS READS SNAPSHOTS EMITS CONSUMES AFTER ASPECTS)
        foreach(item IN LISTS S_${key})
            if(NOT item MATCHES "^[a-z][a-z0-9_]*$")
                message(FATAL_ERROR "system ${S_NAME}: ${key} '${item}' must be lower_snake_case")
            endif()
        endforeach()
    endforeach()
    if(S_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "system ${S_NAME}: unknown arguments: ${S_UNPARSED_ARGUMENTS}")
    endif()

    set(sources)
    foreach(s IN LISTS S_SOURCES)
        list(APPEND sources "${CMAKE_CURRENT_LIST_DIR}/${s}")
    endforeach()

    get_property(known_kernels GLOBAL PROPERTY SIM_KERNEL_NAMES)
    foreach(pair IN LISTS S_KERNELS)
        string(REPLACE "=" ";" parts "${pair}")
        list(LENGTH parts n)
        if(NOT n EQUAL 2)
            message(FATAL_ERROR "system ${S_NAME}: KERNELS entry '${pair}' must be <stem>=<entry>")
        endif()
        list(GET parts 0 kernel)
        list(GET parts 1 entry)
        if(NOT kernel MATCHES "^${S_NAME}_")
            message(FATAL_ERROR "system ${S_NAME}: kernel '${kernel}' must start with '${S_NAME}_'")
        endif()
        if(kernel IN_LIST known_kernels)
            message(FATAL_ERROR "kernel '${kernel}' is declared twice")
        endif()
        sim_add_kernel(${S_NAME} ${kernel} ${entry} kernel_sources)
        list(APPEND sources ${kernel_sources})
        set_property(GLOBAL APPEND PROPERTY SIM_KERNEL_NAMES ${kernel})
        list(APPEND known_kernels ${kernel})
    endforeach()

    set(target sim_system_${S_NAME})
    add_library(${target} OBJECT ${sources})
    sim_target_defaults(${target})
    # A system sees the public C headers (sim/include/sim/), core/ and world/ (included as
    # "core/...", "world/..."), and its own directory. Other systems are not on its path;
    # tools/guards/check.py rejects an include that reaches one anyway.
    target_include_directories(${target}
        PRIVATE "${SIM_SOURCE_ROOT}" "${CMAKE_CURRENT_LIST_DIR}" "${SIM_SLANG_DIR}/include")
    target_link_libraries(${target} PUBLIC sim_public PRIVATE ${S_LINK})

    string(LENGTH "000${S_PHASE}" len)
    math(EXPR start "${len} - 4")
    string(SUBSTRING "000${S_PHASE}" ${start} 4 phase_key)
    set_property(GLOBAL APPEND PROPERTY SIM_SYSTEMS "${phase_key}:${S_NAME}")
    set_property(GLOBAL APPEND PROPERTY SIM_SYSTEM_TARGETS ${target})
    set_property(GLOBAL APPEND PROPERTY SIM_SYSTEM_LINKS ${S_LINK})
    # The aspects this system owns. It must then define registerAspects_${S_NAME}() (see
    # sim/scene/aspects.hpp); the generated table calls it, so a declared aspect cannot go unregistered.
    set_property(GLOBAL PROPERTY SIM_ASPECTS_${S_NAME} ${S_ASPECTS})

    if(SIM_BUILD_TESTS)
        set(tests)
        foreach(t IN LISTS S_TESTS)
            list(APPEND tests "${CMAKE_CURRENT_LIST_DIR}/${t}")
        endforeach()
        # Tests are added after the sim library exists; see sim_add_system_tests(). The sources
        # are joined with commas so the entry stays one element of the property list.
        string(REPLACE ";" "," tests "${tests}")
        set_property(GLOBAL APPEND PROPERTY SIM_SYSTEM_TEST_SETS "${S_NAME}|${CMAKE_CURRENT_LIST_DIR}|${tests}")
    endif()
endfunction()

# One test executable per system, linked against the whole library: a system's tests drive it
# through the public C API, in a world that has every other system too.
function(sim_add_system_tests)
    get_property(sets GLOBAL PROPERTY SIM_SYSTEM_TEST_SETS)
    foreach(entry IN LISTS sets)
        string(REPLACE "|" ";" parts "${entry}")
        list(GET parts 0 name)
        list(GET parts 1 dir)
        list(GET parts 2 tests)
        string(REPLACE "," ";" tests "${tests}")
        add_executable(sim_${name}_tests ${tests})
        sim_target_defaults(sim_${name}_tests)
        target_include_directories(sim_${name}_tests PRIVATE "${dir}")
        target_link_libraries(sim_${name}_tests PRIVATE sim sim_test_main)
        doctest_discover_tests(sim_${name}_tests TEST_PREFIX "${name}." ADD_LABELS 1)
    endforeach()
endfunction()

# Checks the contracts the systems declared (OWNS, READS, EMITS, ...) as one graph. The checking
# code is tools/guards/contracts.py, the same code the guards run, so the rules live in one place.
function(sim_check_contracts)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(NOT Python3_Interpreter_FOUND)
        message(WARNING "Python 3 not found: system contracts were not checked (the guards check them in CI)")
        return()
    endif()
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -I "${PROJECT_SOURCE_DIR}/tools/guards/contracts.py" --root "${PROJECT_SOURCE_DIR}"
        RESULT_VARIABLE rc OUTPUT_VARIABLE out ERROR_VARIABLE err)
    if(NOT rc EQUAL 0)
        message(FATAL_ERROR "system contracts are inconsistent:
${out}${err}")
    endif()
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tools/guards/contracts.py")
endfunction()

# Writes the system and kernel tables. Called once, after every system.cmake has run.
function(sim_generate_registries out_sources)
    sim_check_contracts()
    get_property(systems GLOBAL PROPERTY SIM_SYSTEMS)
    get_property(kernels GLOBAL PROPERTY SIM_KERNEL_NAMES)
    list(SORT systems)
    list(SORT kernels)

    set(decls "")
    set(rows "")
    set(aspect_decls "")
    set(aspect_calls "")
    foreach(entry IN LISTS systems)
        string(REPLACE ":" ";" parts "${entry}")
        list(GET parts 0 phase)
        list(GET parts 1 name)
        math(EXPR phase_num "${phase}")
        string(APPEND decls "std::unique_ptr<System> createSystem_${name}(SystemContext& context);\n")
        string(APPEND rows "    {\"${name}\", ${phase_num}, &createSystem_${name}},\n")
        get_property(aspects GLOBAL PROPERTY SIM_ASPECTS_${name})
        if(aspects)
            string(APPEND aspect_decls "void registerAspects_${name}(scene::AspectRegistry& registry);\n")
            set(declared "")
            foreach(a IN LISTS aspects)
                list(APPEND declared "\"${a}\"")
            endforeach()
            list(JOIN declared ", " declared)
            string(APPEND aspect_calls "    registry.beginOwner(\"${name}\", {${declared}});\n    registerAspects_${name}(registry);\n    registry.endOwner();\n")
        endif()
    endforeach()
    list(LENGTH systems system_count)
    set(content "// Generated by cmake/SimSystem.cmake from every sim/systems/*/system.cmake. Do not edit.
// Order is step order: by PHASE, then by name.
#include \"scene/aspects.hpp\"
#include \"world/system.hpp\"

namespace sim
{
${decls}
const SystemInfo kSystemRegistry[] = {
${rows}    {nullptr, 0, nullptr},
};
const std::size_t kSystemRegistryCount = ${system_count};

${aspect_decls}
namespace scene
{
// Each system registers the prop.json aspects its system.cmake declares, in step order.
void registerSystemAspects([[maybe_unused]] AspectRegistry& registry)
{
${aspect_calls}}
} // namespace scene
} // namespace sim
")
    file(CONFIGURE OUTPUT "${SIM_GENERATED_DIR}/system_table.cpp" CONTENT "${content}" @ONLY)

    set(decls "")
    set(rows "")
    foreach(kernel IN LISTS kernels)
        string(APPEND decls "extern const std::uint8_t sim_spirv_${kernel}[];\nextern const std::size_t sim_spirv_${kernel}_size;\n")
        string(APPEND rows "    {\"${kernel}\", sim_spirv_${kernel}, sim_spirv_${kernel}_size},\n")
    endforeach()
    list(LENGTH kernels kernel_count)
    set(content "// Generated by cmake/SimSystem.cmake from the KERNELS each system declares. Do not edit.
#include \"world/kernel_registry.hpp\"

${decls}
namespace sim
{
const KernelBinary kKernelRegistry[] = {
${rows}    {nullptr, nullptr, 0},
};
const std::size_t kKernelRegistryCount = ${kernel_count};
} // namespace sim
")
    file(CONFIGURE OUTPUT "${SIM_GENERATED_DIR}/kernel_table.cpp" CONTENT "${content}" @ONLY)

    set(${out_sources} "${SIM_GENERATED_DIR}/system_table.cpp;${SIM_GENERATED_DIR}/kernel_table.cpp" PARENT_SCOPE)
endfunction()
