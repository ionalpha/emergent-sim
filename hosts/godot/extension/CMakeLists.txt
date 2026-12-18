# The Godot side: a GDExtension that drives the simulation library through its C API and runs
# the GPU backend on Godot's RenderingDevice. Output goes straight into hosts/godot/bin/.
#
#   HostWindow  keeps tests and scripted runs off screen and unfocused; only play takes focus
#   SimRoom     owns the SimWorld, steps it, mirrors every object as a mesh, shows the heat slice
#   room_look   materials and the shell's openings, read from hosts/godot/look/*.json and
#               content/materials/ (presentation only; environment and lights live in main.tscn)
#   PlayerView  one local player: their character's input and the camera (first person, third
#               person, ghost). Presentation only; the simulation never sees the camera.
#   RdCompute   SimComputeHost on RenderingDevice: the only engine GPU code. The simulation
#               library decides what runs (sim_heat_gpu_*); this only creates and dispatches.

add_library(simgame SHARED
    src/register_types.cpp
    src/host_window.cpp
    src/host_window.hpp
    src/room_look.cpp
    src/room_look.hpp
    src/room_finish.hpp
    src/sim_room.cpp
    src/sim_room.hpp
    src/steam_plume.cpp
    src/steam_plume.hpp
    src/player_view.cpp
    src/player_view.hpp
    src/rd_compute.cpp
    src/rd_compute.hpp)

target_link_libraries(simgame PRIVATE godot-cpp sim)

set(SIM_GAME_BIN "${PROJECT_SOURCE_DIR}/hosts/godot/bin")
if(WIN32)
    set(SIM_GAME_PREFIX "")
else()
    set(SIM_GAME_PREFIX "lib")
endif()
set_target_properties(simgame PROPERTIES
    OUTPUT_NAME "simgame"
    PREFIX "${SIM_GAME_PREFIX}"
    LIBRARY_OUTPUT_DIRECTORY "$<1:${SIM_GAME_BIN}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${SIM_GAME_BIN}>"
    PDB_OUTPUT_DIRECTORY "$<1:${SIM_GAME_BIN}>")

# The playable room is read from content/ by the extension. The water room bundle (used by the
# causality test and available as scene_path) is copied into the Godot project on every build so
# the editor, the tests and an export read the same bytes as the headless host. The copy is
# generated and ignored by git (hosts/godot/.gitignore); export_presets.cfg includes it.
set(SIM_ROOM_SCENE "${PROJECT_SOURCE_DIR}/content/scenes/water_room/bundle.json")
set(SIM_ROOM_SCENE_COPY "${PROJECT_SOURCE_DIR}/hosts/godot/content/water_room/bundle.json")
add_custom_target(simgame_room_scene ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_SOURCE_DIR}/hosts/godot/content/water_room"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SIM_ROOM_SCENE}" "${SIM_ROOM_SCENE_COPY}"
    COMMENT "Copying the water room bundle into the Godot project"
    VERBATIM)
add_dependencies(simgame simgame_room_scene)

if(MSVC)
    target_compile_options(simgame PRIVATE /W4 /permissive-)
endif()
