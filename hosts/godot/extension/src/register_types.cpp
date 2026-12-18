#include "host_window.hpp"
#include "player_view.hpp"
#include "room_look.hpp"
#include "sim_room.hpp"
#include "spill_bench.hpp"
#include "steam_plume.hpp"

#include <gdextension_interface.h>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

namespace
{
void initialize_simgame(ModuleInitializationLevel level)
{
    if (level != MODULE_INITIALIZATION_LEVEL_SCENE)
        return;
    GDREGISTER_CLASS(HostWindow);
    GDREGISTER_CLASS(SimRoom);
    GDREGISTER_CLASS(SpillBench);
    GDREGISTER_CLASS(PlayerView);
    GDREGISTER_CLASS(SteamPlume);
}

void uninitialize_simgame(ModuleInitializationLevel level)
{
    if (level == MODULE_INITIALIZATION_LEVEL_SCENE)
        look::releaseCaches();
}
} // namespace

extern "C" GDExtensionBool GDE_EXPORT simgame_library_init(
    GDExtensionInterfaceGetProcAddress get_proc_address,
    GDExtensionClassLibraryPtr library,
    GDExtensionInitialization* initialization)
{
    GDExtensionBinding::InitObject init(get_proc_address, library, initialization);
    init.register_initializer(initialize_simgame);
    init.register_terminator(uninitialize_simgame);
    init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
    return init.init();
}
