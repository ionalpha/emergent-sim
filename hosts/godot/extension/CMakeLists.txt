# The Godot side: a GDExtension that drives the simulation library through its C API and runs
# the GPU backend on Godot's RenderingDevice. Output goes straight into hosts/godot/bin/.
#
#   SimRoom     owns the SimWorld, steps it, mirrors every object as a mesh, shows the heat slice
#   PlayerView  one local player: their character's input and the camera (first person, third
#               person, ghost). Presentation only; the simulation never sees the camera.
#   RdCompute   SimComputeHost on RenderingDevice: the only engine GPU code. The simulation
#               library decides what runs (sim_heat_gpu_*); this only creates and dispatches.

add_library(simgame SHARED
    src/register_types.cpp
    src/sim_room.cpp
    src/sim_room.hpp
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

# The room comes from data. Copy the scene into the Godot project on every build so the editor,
# the tests and an export read the same bytes as the headless host. The copy is generated and
# ignored by git (hosts/godot/.gitignore); export_presets.cfg includes it in packages.
set(SIM_ROOM_SCENE "${PROJECT_SOURCE_DIR}/content/scenes/room/scene.json")
set(SIM_ROOM_SCENE_COPY "${PROJECT_SOURCE_DIR}/hosts/godot/content/room/scene.json")
add_custom_target(simgame_room_scene ALL
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${PROJECT_SOURCE_DIR}/hosts/godot/content/room"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${SIM_ROOM_SCENE}" "${SIM_ROOM_SCENE_COPY}"
    COMMENT "Copying the room scene into the Godot project"
    VERBATIM)
add_dependencies(simgame simgame_room_scene)

if(MSVC)
    target_compile_options(simgame PRIVATE /W4 /permissive-)
endif()
