#include "host_window.hpp"

#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/engine_debugger.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/window.hpp>

using namespace godot;

namespace
{
// Outside any monitor layout. Windows keeps a window here once it exists, and Godot still renders
// it, so the viewport can be read back for screenshots.
const Vector2i kOffScreen(-20000, -20000);

bool hasDisplay()
{
    return DisplayServer::get_singleton()->get_name() != "headless";
}
} // namespace

bool HostWindow::is_interactive()
{
    if (!hasDisplay())
        return false;
    if (OS::get_singleton()->get_cmdline_user_args().has("--play"))
        return true;
    // A run started with the editor's play button has the remote debugger attached.
    return EngineDebugger::get_singleton()->is_active();
}

void HostWindow::_ready()
{
    if (Engine::get_singleton()->is_editor_hint() || !hasDisplay())
        return;
    Window* window = get_window();
    if (!is_interactive())
    {
        window->set_position(kOffScreen);
        return;
    }
    window->set_flag(Window::FLAG_NO_FOCUS, false);
    window->move_to_center();
    window->grab_focus();
    DisplayServer::get_singleton()->window_move_to_foreground();
}
