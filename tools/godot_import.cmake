# Runs Godot's import pass so the project lists the extension in .godot/extension_list.cfg.
#
#   cmake -DGODOT=<godot console exe> -DPROJECT=<game dir> -P tools/godot_import.cmake
#
# On a fresh project Godot 4.8 discovers the extension during the scan and loads it mid-session.
# With a class registered, that process segfaults on exit after the import has finished and
# extension_list.cfg has been written. The next run loads the extension at startup and exits
# cleanly. So: run once, and if that run failed, run again and require the second to pass.

if(NOT GODOT OR NOT PROJECT)
    message(FATAL_ERROR "usage: cmake -DGODOT=<exe> -DPROJECT=<dir> -P godot_import.cmake")
endif()

execute_process(COMMAND "${GODOT}" --headless --path "${PROJECT}" --import
                RESULT_VARIABLE first OUTPUT_QUIET ERROR_QUIET)
if(first EQUAL 0)
    return()
endif()

message(STATUS "first import exited with '${first}' (known crash on first extension load); retrying")
execute_process(COMMAND "${GODOT}" --headless --path "${PROJECT}" --import
                RESULT_VARIABLE second)
if(NOT second EQUAL 0)
    message(FATAL_ERROR "Godot import failed twice: '${first}', then '${second}'")
endif()
if(NOT EXISTS "${PROJECT}/.godot/extension_list.cfg")
    message(FATAL_ERROR "import finished but .godot/extension_list.cfg is missing")
endif()
