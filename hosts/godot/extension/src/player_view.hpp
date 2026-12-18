#pragma once

#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/input_event.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/node3d.hpp>
#include <godot_cpp/variant/node_path.hpp>

class SimRoom;

// One local player: turns keyboard and mouse into their character's input, and places the camera.
//
// Views (presentation only; the simulation never learns which one is in use):
//   first person  camera at the character's eyes, own body hidden
//   third person  camera behind and above, pulled in when a wall is in the way (asks the sim's
//                 raycast, so it sees the same walls the character collides with)
//   ghost         free camera that flies through walls; the character gets no input and stands
//                 where it was, still simulated
//
// Keys: WASD move, mouse look, Space jump, Shift sprint, F shake the room, V first/third person,
// G ghost on/off (in ghost: Space/E up, Ctrl/Q down, Shift fast), H heat overlay on/off (starts
// off), F2 HUD on/off. Click captures the mouse, Esc releases it.
//
// Pass `-- --autopilot` on the command line to have the player walk a square and cycle through
// every view, printing where it got to, then quit. The headless smoke test uses this.
class PlayerView : public godot::Node3D
{
    GDCLASS(PlayerView, godot::Node3D)

public:
    enum class Mode
    {
        FirstPerson,
        ThirdPerson,
        Ghost,
    };

    void _ready() override;
    void _physics_process(double delta) override;
    void _process(double delta) override;
    void _unhandled_input(const godot::Ref<godot::InputEvent>& event) override;

    void set_room(const godot::NodePath& path) { m_roomPath = path; }
    godot::NodePath get_room() const { return m_roomPath; }
    void set_help_label(const godot::NodePath& path) { m_helpPath = path; }
    godot::NodePath get_help_label() const { return m_helpPath; }
    void set_spawn(const godot::Vector3& feet) { m_spawn = feet; }
    godot::Vector3 get_spawn() const { return m_spawn; }

    int64_t get_character() const { return m_character; }
    godot::String get_mode_name() const;
    void toggle_ghost();
    void toggle_person();

protected:
    static void _bind_methods();

private:
    void _notification(int what);
    void setMode(Mode mode);
    void sendInput();
    void flyGhost(double delta);
    void placeCamera();
    void updateHelp();
    void toggle_hud();
    void runAutopilot();
    godot::Vector3 forward() const;

    godot::NodePath m_roomPath;
    godot::NodePath m_helpPath;
    godot::Vector3 m_spawn{1.0f, 0.05f, 2.4f};

    SimRoom* m_room = nullptr;
    godot::Camera3D* m_camera = nullptr;
    godot::Label* m_help = nullptr;
    int64_t m_character = 0;

    Mode m_mode = Mode::FirstPerson;
    Mode m_bodyMode = Mode::FirstPerson; // the view to return to when leaving ghost
    double m_yaw = 0.0;                  // radians about +Y; 0 looks toward -Z
    double m_pitch = 0.0;
    godot::Vector3 m_ghostPosition;
    struct GripButtons
    {
        bool left = false;
        bool begin = false;
        bool charging = false;
        bool releaseThrow = false;
    };
    GripButtons m_grip;
    bool m_jumpQueued = false;
    bool m_shakeQueued = false;
    bool m_wipeQueued = false;
    bool m_hobQueued = false;
    bool m_plugQueued = false;

    bool m_autopilot = false;
    int m_autopilotTick = 0;
};
