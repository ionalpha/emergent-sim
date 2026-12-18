extends SceneTree
# A scripted shot for the pull request GIF, recorded with Godot's Movie Maker:
#
#   Godot --path hosts/godot --resolution 1280x720 --write-movie <dir>/frame.png --fixed-fps 30 \
#         -s res://tools/movie.gd
#
# <dir> must exist. Movie Maker steps the engine at exactly 1/30 s per frame and this script reads
# only its own frame counter, never the clock, so the camera path and the simulation steps are the
# same on every run of the same build. The simulation takes no random input: the default room and
# the absence of any player input are the whole of its "seed".
#
# The first WARMUP frames let the global illumination settle and are not part of the shot;
# tools/media/make_gif.py drops them. The shot pans from the door to the window in daylight, turns
# the heat overlay on with the H key, then off again.

const WARMUP := 60
const SHOT := 180               # frames after the warmup: 6 seconds at 30 fps
const PAN_START := 20
const PAN_END := 110
const OVERLAY_ON := 120
const OVERLAY_OFF := 160

const EYE := Vector3(0.7, 1.5, 0.7)
const LOOK_DOOR := Vector3(3.0, 1.0, 3.0)
const LOOK_WINDOW := Vector3(4.0, 1.3, 1.5)

var _frame := 0
var _camera: Camera3D


func _initialize() -> void:
    root.add_child((load("res://main.tscn") as PackedScene).instantiate())
    _camera = Camera3D.new()
    _camera.fov = 75.0
    root.add_child(_camera)
    _aim(0.0)


func _process(_delta: float) -> bool:
    _frame += 1
    if _frame == 1:
        # The room's scene finishes its _ready after _initialize: its player camera becomes
        # current and PlayerView captures the mouse. Take both back.
        _camera.make_current()
        Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
        # A clean frame: the status text carries the state hash, which would make frames differ
        # from run to run.
        var hud := root.get_node_or_null("Main/HUD") as CanvasLayer
        if hud != null:
            hud.visible = false
    var shot := _frame - WARMUP
    if shot >= 0:
        var t := clampf(float(shot - PAN_START) / float(PAN_END - PAN_START), 0.0, 1.0)
        _aim(smoothstep(0.0, 1.0, t))
    if shot == OVERLAY_ON or shot == OVERLAY_OFF:
        _press_h()
    if shot >= SHOT:
        quit()
        return true
    return false


func _aim(t: float) -> void:
    _camera.global_position = EYE
    _camera.look_at(LOOK_DOOR.lerp(LOOK_WINDOW, t))


# The key event a player's H press produces, so the shot also exercises the toggle.
func _press_h() -> void:
    var key := InputEventKey.new()
    key.physical_keycode = KEY_H
    key.keycode = KEY_H
    key.pressed = true
    root.push_input(key)
