#pragma once

#include <godot_cpp/classes/node.hpp>

// Keeps automated Godot runs out of the way of the person using the machine.
//
// project.godot sets display/window/size/no_focus, so no launch takes keyboard focus or comes to
// the foreground. This node is an autoload, so its _ready runs before the main scene's:
//   interactive  (started from the Godot editor, or with `-- --play`): the window becomes a
//                normal one again, centred, focused and in front
//   anything else (tests, scripted runs, captures): the window moves off every screen. It still
//                renders, so screenshots and recordings read the viewport as usual.
//
// The off-screen move happens here because Godot clamps the initial position in project.godot to
// a screen. So the window is visible, unfocused, for the few frames before the main scene loads.
class HostWindow : public godot::Node
{
    GDCLASS(HostWindow, godot::Node)

public:
    void _ready() override;

    // True when a person is playing: started from the editor or with `-- --play`, and not
    // headless. Anything that grabs the mouse or keyboard checks this first.
    static bool is_interactive();

protected:
    static void _bind_methods() {}
};
