# Downloads the pinned Godot editor and Slang compiler into .deps/.
# Usage (from the repo root): cmake -P tools/bootstrap.cmake
# Safe to run again: anything already present is skipped. Every archive is checked against the
# SHA-256 pinned in cmake/Versions.cmake before it is extracted.
#
# Also points git at the repository's hooks (.githooks), so the pre-push checks run.

cmake_minimum_required(VERSION 3.24)

get_filename_component(ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
include("${ROOT}/cmake/Versions.cmake")
set(DEPS "${ROOT}/.deps")
file(MAKE_DIRECTORY "${DEPS}")

if(CMAKE_HOST_WIN32)
    set(GODOT_ASSET "Godot_v${SIM_GODOT_VERSION}_win64.exe.zip")
    set(GODOT_SHA256 "${SIM_GODOT_SHA256_WINDOWS}")
    set(SLANG_ASSET "slang-${SIM_SLANG_VERSION}-windows-x86_64.zip")
    set(SLANG_SHA256 "${SIM_SLANG_SHA256_WINDOWS}")
elseif(CMAKE_HOST_UNIX AND NOT APPLE)
    set(GODOT_ASSET "Godot_v${SIM_GODOT_VERSION}_linux.x86_64.zip")
    set(GODOT_SHA256 "${SIM_GODOT_SHA256_LINUX}")
    set(SLANG_ASSET "slang-${SIM_SLANG_VERSION}-linux-x86_64-glibc-2.28.zip")
    set(SLANG_SHA256 "${SIM_SLANG_SHA256_LINUX}")
else()
    message(FATAL_ERROR "bootstrap: only Windows x64 and Linux x64 are set up so far")
endif()

function(fetch_and_extract name url sha256 dest)
    if(EXISTS "${dest}/.complete")
        message(STATUS "${name}: already present in ${dest}")
        return()
    endif()
    set(archive "${DEPS}/download-${name}.zip")
    message(STATUS "${name}: downloading ${url}")
    file(DOWNLOAD "${url}" "${archive}" SHOW_PROGRESS STATUS status TLS_VERIFY ON
         EXPECTED_HASH SHA256=${sha256})
    list(GET status 0 code)
    if(NOT code EQUAL 0)
        list(GET status 1 msg)
        file(REMOVE "${archive}")
        message(FATAL_ERROR "${name}: download failed: ${msg}")
    endif()
    file(REMOVE_RECURSE "${dest}")
    file(ARCHIVE_EXTRACT INPUT "${archive}" DESTINATION "${dest}")
    file(REMOVE "${archive}")
    file(WRITE "${dest}/.complete" "${url}\n")
    message(STATUS "${name}: extracted to ${dest}")
endfunction()

# PsychroLib, the reference for the humid-air tables. Two files, each checked against its hash.
# Used only by tools/humid; nothing in sim/ links it.
set(PSYCHROLIB_DIR "${DEPS}/psychrolib-${SIM_PSYCHROLIB_TAG}")
if(NOT EXISTS "${PSYCHROLIB_DIR}/.complete")
    file(REMOVE_RECURSE "${PSYCHROLIB_DIR}")
    file(MAKE_DIRECTORY "${PSYCHROLIB_DIR}")
    set(psy_base "https://raw.githubusercontent.com/psychrometrics/psychrolib/${SIM_PSYCHROLIB_COMMIT}")
    foreach(pair "src/python/psychrolib.py|psychrolib.py|${SIM_PSYCHROLIB_PY_SHA256}"
                 "LICENSE.txt|LICENSE.txt|${SIM_PSYCHROLIB_LICENSE_SHA256}")
        string(REPLACE "|" ";" parts "${pair}")
        list(GET parts 0 remote)
        list(GET parts 1 local)
        list(GET parts 2 hash)
        message(STATUS "psychrolib: downloading ${remote}")
        file(DOWNLOAD "${psy_base}/${remote}" "${PSYCHROLIB_DIR}/${local}" STATUS status TLS_VERIFY ON
             EXPECTED_HASH SHA256=${hash})
        list(GET status 0 code)
        if(NOT code EQUAL 0)
            list(GET status 1 msg)
            file(REMOVE_RECURSE "${PSYCHROLIB_DIR}")
            message(FATAL_ERROR "psychrolib: download of ${remote} failed: ${msg}")
        endif()
    endforeach()
    file(WRITE "${PSYCHROLIB_DIR}/.complete" "${SIM_PSYCHROLIB_COMMIT}
")
else()
    message(STATUS "psychrolib: already present in ${PSYCHROLIB_DIR}")
endif()

fetch_and_extract(godot
    "https://github.com/godotengine/godot/releases/download/${SIM_GODOT_VERSION}/${GODOT_ASSET}"
    "${GODOT_SHA256}"
    "${DEPS}/godot-${SIM_GODOT_VERSION}")

fetch_and_extract(slang
    "https://github.com/shader-slang/slang/releases/download/v${SIM_SLANG_VERSION}/${SLANG_ASSET}"
    "${SLANG_SHA256}"
    "${DEPS}/slang-${SIM_SLANG_VERSION}")

# Hooks. Skipped outside a git checkout (a source archive, or CI's own checkout step).
find_program(GIT git)
if(GIT AND EXISTS "${ROOT}/.git")
    execute_process(COMMAND "${GIT}" -C "${ROOT}" config core.hooksPath .githooks RESULT_VARIABLE hooks_result)
    if(hooks_result EQUAL 0)
        message(STATUS "hooks: core.hooksPath set to .githooks")
    else()
        message(WARNING "hooks: could not set core.hooksPath; run: git config core.hooksPath .githooks")
    endif()
    # Git LFS filters for this clone. --skip-repo leaves hooks alone: .githooks/pre-push does the
    # LFS upload itself.
    execute_process(COMMAND "${GIT}" -C "${ROOT}" lfs install --local --skip-repo
                    RESULT_VARIABLE lfs_result OUTPUT_QUIET ERROR_QUIET)
    if(lfs_result EQUAL 0)
        message(STATUS "lfs: filters installed")
    else()
        message(WARNING "lfs: Git LFS not found. Meshes, textures and audio need it: https://git-lfs.com")
    endif()
endif()

message(STATUS "bootstrap: done")
