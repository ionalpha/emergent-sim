#include "player_view.hpp"

#include "host_window.hpp"
#include "sim_room.hpp"
#include "sim/rigid_bodies.h"

#include <godot_cpp/classes/canvas_layer.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/variant/utility_functions.hpp>

#include <algorithm>
#include <cmath>

using namespace godot;

namespace
{
constexpr double kMouseSensitivity = 0.0025; // radians per pixel
constexpr double kMaxPitch = 1.5;            // just short of straight up or down
constexpr float kBoomLength = 2.6f;          // third person: metres behind the head
constexpr float kBoomPivotAboveFeet = 1.55f;
constexpr float kCameraClearance = 0.15f;    // kept between the camera and a wall
constexpr float kGhostSpeed = 3.0f;
constexpr float kGhostFastSpeed = 9.0f;
constexpr float kShakeStrength = 4.0f;
constexpr double kTwoPi = 6.283185307179586;

bool held(Key key)
{
    return Input::get_singleton()->is_physical_key_pressed(key);
}
} // namespace

void PlayerView::_bind_methods()
{
    ClassDB::bind_method(D_METHOD("set_room", "path"), &PlayerView::set_room);
    ClassDB::bind_method(D_METHOD("get_room"), &PlayerView::get_room);
    ClassDB::bind_method(D_METHOD("set_help_label", "path"), &PlayerView::set_help_label);
    ClassDB::bind_method(D_METHOD("get_help_label"), &PlayerView::get_help_label);
    ClassDB::bind_method(D_METHOD("set_spawn", "feet"), &PlayerView::set_spawn);
    ClassDB::bind_method(D_METHOD("get_spawn"), &PlayerView::get_spawn);
    ClassDB::bind_method(D_METHOD("get_character"), &PlayerView::get_character);
    ClassDB::bind_method(D_METHOD("get_mode_name"), &PlayerView::get_mode_name);
    ClassDB::bind_method(D_METHOD("toggle_ghost"), &PlayerView::toggle_ghost);
    ClassDB::bind_method(D_METHOD("toggle_person"), &PlayerView::toggle_person);

    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "room", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "SimRoom"),
                 "set_room", "get_room");
    ADD_PROPERTY(PropertyInfo(Variant::NODE_PATH, "help_label", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Label"),
                 "set_help_label", "get_help_label");
    ADD_PROPERTY(PropertyInfo(Variant::VECTOR3, "spawn"), "set_spawn", "get_spawn");
}

void PlayerView::_ready()
{
    if (Engine::get_singleton()->is_editor_hint())
        return;
    // Queue this tick's input before SimRoom steps the world in its own physics process.
    set_physics_process_priority(-10);

    m_room = Object::cast_to<SimRoom>(get_node_or_null(m_roomPath));
    if (!m_room || !m_room->has_world())
    {
        UtilityFunctions::push_error("PlayerView: 'room' must point at a SimRoom with a world");
        set_physics_process(false);
        set_process(false);
        return;
    }
    if (!m_helpPath.is_empty())
        m_help = Object::cast_to<Label>(get_node_or_null(m_helpPath));

    m_camera = memnew(Camera3D);
    m_camera->set_name("Camera");
    // Keep vertical framing across aspect ratios. 60.44 degrees gives 92 horizontally at 16:9.
    m_camera->set_fov(60.44f);
    m_camera->set_near(0.05f);
    add_child(m_camera);
    m_camera->make_current();

    m_character = m_room->add_character(m_spawn);
    if (m_character == 0)
        UtilityFunctions::push_error("PlayerView: could not add a character at ", m_spawn);

    // Face into the room: toward the far (-Z) wall.
    m_yaw = 0.0;
    m_pitch = -0.1;

    const PackedStringArray args = OS::get_singleton()->get_cmdline_user_args();
    m_autopilot = args.has("--autopilot");
    // Never capture the mouse in a run nobody is playing: its window is off screen.
    if (!m_autopilot && HostWindow::is_interactive())
        Input::get_singleton()->set_mouse_mode(Input::MOUSE_MODE_CAPTURED);

    setMode(Mode::FirstPerson);
    placeCamera();
}

String PlayerView::get_mode_name() const
{
    switch (m_mode)
    {
    case Mode::FirstPerson: return "first person";
    case Mode::ThirdPerson: return "third person";
    case Mode::Ghost: return "ghost";
    }
    return "";
}

void PlayerView::_notification(int what)
{
    if (what == NOTIFICATION_APPLICATION_FOCUS_OUT)
        m_grip = {};
}

void PlayerView::setMode(Mode mode)
{
    if (mode == Mode::Ghost && m_mode != Mode::Ghost && m_camera)
        m_ghostPosition = m_camera->get_global_position();
    if (mode == Mode::Ghost)
        m_grip = {};
    m_mode = mode;
    if (mode != Mode::Ghost)
        m_bodyMode = mode;
    // Only the first-person view hides the body: it would fill the screen from inside.
    if (m_room && m_character != 0)
        m_room->set_object_visible(m_character, mode != Mode::FirstPerson);
    updateHelp();
}

void PlayerView::toggle_ghost()
{
    setMode(m_mode == Mode::Ghost ? m_bodyMode : Mode::Ghost);
}

// Hides the layer that holds the help label (the HUD in main.tscn: status, help and crosshair),
// so the room can be filmed without text over it. View only: nothing is sent to the world.
void PlayerView::toggle_hud()
{
    if (!m_help)
        return;
    if (auto* layer = Object::cast_to<CanvasLayer>(m_help->get_parent()))
        layer->set_visible(!layer->is_visible());
    else
        m_help->set_visible(!m_help->is_visible());
}

void PlayerView::toggle_person()
{
    if (m_mode == Mode::Ghost)
        return;
    setMode(m_mode == Mode::FirstPerson ? Mode::ThirdPerson : Mode::FirstPerson);
}

Vector3 PlayerView::forward() const
{
    return Vector3(static_cast<float>(-std::sin(m_yaw)), 0.0f, static_cast<float>(-std::cos(m_yaw)));
}

void PlayerView::_unhandled_input(const Ref<InputEvent>& event)
{
    if (!m_room)
        return;
    Input* input = Input::get_singleton();

    if (const auto* motion = Object::cast_to<InputEventMouseMotion>(event.ptr()))
    {
        if (input->get_mouse_mode() != Input::MOUSE_MODE_CAPTURED && HostWindow::is_interactive())
            return;
        const Vector2 rel = motion->get_screen_relative();
        m_yaw = std::remainder(m_yaw - rel.x * kMouseSensitivity, kTwoPi);
        m_pitch = std::clamp(m_pitch - rel.y * kMouseSensitivity, -kMaxPitch, kMaxPitch);
        return;
    }
    if (const auto* button = Object::cast_to<InputEventMouseButton>(event.ptr()))
    {
        if (input->get_mouse_mode() != Input::MOUSE_MODE_CAPTURED && HostWindow::is_interactive())
        {
            if (button->is_pressed())
                input->set_mouse_mode(Input::MOUSE_MODE_CAPTURED);
            return;
        }
        if (m_mode == Mode::Ghost)
            return;
        if (button->get_button_index() == MOUSE_BUTTON_LEFT)
        {
            if (button->is_pressed())
                m_grip = {true, true, false, false};
            else if (!m_grip.releaseThrow)
                m_grip = {};
        }
        else if (button->get_button_index() == MOUSE_BUTTON_RIGHT && m_grip.left)
        {
            if (!button->is_pressed() && m_grip.charging)
                m_grip.releaseThrow = true;
            m_grip.charging = button->is_pressed();
        }
        return;
    }
    const auto* key = Object::cast_to<InputEventKey>(event.ptr());
    if (!key || !key->is_pressed() || key->is_echo())
        return;
    switch (key->get_physical_keycode())
    {
    case KEY_ESCAPE:
        m_grip = {};
        input->set_mouse_mode(Input::MOUSE_MODE_VISIBLE);
        break;
    case KEY_G: toggle_ghost(); break;
    case KEY_V: toggle_person(); break;
    case KEY_H:
        m_room->set_heat_overlay(!m_room->get_heat_overlay());
        updateHelp();
        break;
    case KEY_SPACE: m_jumpQueued = true; break;
    case KEY_F: m_shakeQueued = true; break;
    case KEY_X: m_wipeQueued = true; break;
    case KEY_E:
        if (m_mode == Mode::Ghost)
            return;
        m_hobQueued = true;
        break;
    case KEY_L:
        if (m_mode != Mode::Ghost)
            m_room->toggle_tank(m_character);
        break;
    case KEY_R:
        if (m_mode == Mode::Ghost)
            return;
        m_plugQueued = true;
        break;
    case KEY_F1: m_room->toggle_inspector(); break;
    case KEY_F2: toggle_hud(); break;
    default: return;
    }
    get_viewport()->set_input_as_handled();
}

void PlayerView::_physics_process(double)
{
    if (!m_room || m_character == 0)
        return;
    if (m_autopilot)
        runAutopilot();
    sendInput();
}

// One input per physics tick, addressed to this player's character. In ghost mode nothing is
// sent: the character stands still, and the view has no way to affect the world.
void PlayerView::sendInput()
{
    if (m_mode == Mode::Ghost)
    {
        m_jumpQueued = false;
        m_shakeQueued = false;
        m_wipeQueued = false;
        m_hobQueued = false;
        m_plugQueued = false;
        return;
    }
    Vector2 move;
    if (!m_autopilot)
    {
        const float f = (held(KEY_W) ? 1.0f : 0.0f) - (held(KEY_S) ? 1.0f : 0.0f);
        const float r = (held(KEY_D) ? 1.0f : 0.0f) - (held(KEY_A) ? 1.0f : 0.0f);
        const Vector3 fwd = forward();
        const Vector3 right(-fwd.z, 0.0f, fwd.x);
        const Vector3 wish = fwd * f + right * r;
        move = Vector2(wish.x, wish.z);
        if (move.length_squared() > 1.0f)
            move = move.normalized();
    }
    else
    {
        // Autopilot walks a square, one side per second.
        const int side = (m_autopilotTick / 60) % 4;
        const Vector2 dirs[4] = {Vector2(1, 0), Vector2(0, -1), Vector2(-1, 0), Vector2(0, 1)};
        move = dirs[side];
    }
    const bool sprint = !m_autopilot && held(KEY_SHIFT);
    m_room->input_character(m_character, move, m_yaw, m_jumpQueued, sprint);
    if (m_grip.left)
    {
        const Basis look = Basis(Vector3(0, 1, 0), static_cast<float>(m_yaw)) *
                           Basis(Vector3(1, 0, 0), static_cast<float>(m_pitch));
        const int command = m_grip.begin ? SIM_GRIP_BEGIN : m_grip.releaseThrow ? SIM_GRIP_THROW :
                            m_grip.charging ? SIM_GRIP_CHARGE : SIM_GRIP_HOLD;
        if (!m_room->input_grip(m_character, -look.get_column(2), command) || command == SIM_GRIP_THROW)
            m_grip = {};
        m_grip.begin = false;
    }
    if (m_shakeQueued)
        m_room->shake(kShakeStrength, m_character);
    if (m_wipeQueued)
        m_room->wipe(m_character);
    if (m_hobQueued)
        m_room->toggle_hob(m_character);
    if (m_plugQueued)
        m_room->toggle_plug(m_character);
    m_hobQueued = false;
    m_plugQueued = false;
    m_jumpQueued = false;
    m_shakeQueued = false;
    m_wipeQueued = false;
}

void PlayerView::_process(double delta)
{
    if (!m_room || !m_camera)
        return;
    if (m_mode == Mode::Ghost)
        flyGhost(delta);
    placeCamera();
}

void PlayerView::flyGhost(double delta)
{
    if (m_autopilot)
        return;
    const Basis look = Basis(Vector3(0, 1, 0), static_cast<float>(m_yaw)) *
                       Basis(Vector3(1, 0, 0), static_cast<float>(m_pitch));
    const Vector3 fwd = -look.get_column(2);
    const Vector3 right = look.get_column(0);
    Vector3 v;
    v += fwd * ((held(KEY_W) ? 1.0f : 0.0f) - (held(KEY_S) ? 1.0f : 0.0f));
    v += right * ((held(KEY_D) ? 1.0f : 0.0f) - (held(KEY_A) ? 1.0f : 0.0f));
    v.y += ((held(KEY_SPACE) || held(KEY_E)) ? 1.0f : 0.0f) - ((held(KEY_CTRL) || held(KEY_Q)) ? 1.0f : 0.0f);
    if (v.length_squared() > 1.0f)
        v = v.normalized();
    const float speed = held(KEY_SHIFT) ? kGhostFastSpeed : kGhostSpeed;
    m_ghostPosition += v * speed * static_cast<float>(delta);
}

void PlayerView::placeCamera()
{
    const Basis look = Basis(Vector3(0, 1, 0), static_cast<float>(m_yaw)) *
                       Basis(Vector3(1, 0, 0), static_cast<float>(m_pitch));
    if (m_mode == Mode::Ghost)
    {
        m_camera->set_global_transform(Transform3D(look, m_ghostPosition));
        return;
    }
    const Dictionary state = m_room->character_state(m_character);
    if (state.is_empty())
        return;
    const Vector3 feet = state["feet"];
    if (m_mode == Mode::FirstPerson)
    {
        m_camera->set_global_transform(Transform3D(look, feet + Vector3(0, SIM_CHARACTER_EYE_HEIGHT, 0)));
        return;
    }
    // Third person: a boom from above the shoulders back along the view, shortened if the sim
    // says something solid is in the way.
    const Vector3 pivot = feet + Vector3(0, kBoomPivotAboveFeet, 0);
    const Vector3 back = look.get_column(2) * kBoomLength;
    float reach = 1.0f;
    const Dictionary hit = m_room->raycast(pivot, back, m_character);
    if (!hit.is_empty())
        reach = std::max(0.0f, static_cast<float>(hit["fraction"]) - kCameraClearance / kBoomLength);
    m_camera->set_global_transform(Transform3D(look, pivot + back * reach));
}

void PlayerView::updateHelp()
{
    if (!m_help)
        return;
    String text = String("view: ") + get_mode_name() + "\n";
    if (m_mode == Mode::Ghost)
        text += "WASD fly, Space/E up, Ctrl/Q down, Shift fast\nG back to your body";
    else
        text += "WASD move, Space jump, Shift sprint, F shake the room, X wipe\nV first/third person, G ghost, F1 inspector, F2 hide HUD\n"
                "Hold left to carry, release to drop. Hold right to charge, release to throw.";
    text += String("\nH heat overlay (") + (m_room && m_room->get_heat_overlay() ? "on" : "off") + ")";
    text += ", click to capture the mouse, Esc to release";
    m_help->set_text(text);
}

// Exercises every view and the character for the smoke test: walk a square while switching
// first -> third -> ghost -> back, then report and quit.
void PlayerView::runAutopilot()
{
    ++m_autopilotTick;
    if (m_autopilotTick == 60)
        toggle_person(); // third person
    if (m_autopilotTick == 120)
        toggle_ghost();  // ghost
    if (m_autopilotTick == 150)
        toggle_ghost();  // back to third person
    if (m_autopilotTick == 170)
        toggle_person(); // first person
    if (m_autopilotTick == 90)
        m_jumpQueued = true;
    if (m_autopilotTick == 100)
        m_shakeQueued = true;
    if (m_autopilotTick == 110)
        m_wipeQueued = true; // refused cleanly when no towel and wet pane are in reach
    if (m_autopilotTick == 200)
    {
        const Dictionary s = m_room->character_state(m_character);
        UtilityFunctions::print("autopilot: step ", m_room->step_count(), ", view ", get_mode_name(), ", feet ",
                                s["feet"], ", grounded ", s["grounded"], ", camera ",
                                m_camera->get_global_position(), ", hash ", m_room->state_hash());
        get_tree()->quit(0);
    }
}
