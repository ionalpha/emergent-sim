extends SceneTree
# Plays a shot file with Godot's Movie Maker. Normally run through tools/media/record_shot.py, which
# also turns the frames into a GIF; by hand:
#
#   Godot --path hosts/godot --resolution 1280x720 --write-movie <dir>/frame.png --fixed-fps 30 \
#         -s res://tools/movie.gd -- res://look/shots/showcase.json
#
# <dir> must exist. The argument after `--` is the shot file (default: the showcase). Its format is in
# hosts/godot/look/README.md.
#
# Everything is keyed by simulation step, never by time. Inputs are delivered as key events through
# Godot's input system just before the step they name, so PlayerView reads them exactly as it reads
# a keyboard, and a shot cannot do anything a player cannot. The camera is a function of the step
# count, so the same shot gives the same pictures whatever the frame rate. When the shot ends the
# script prints one line with the state hash:
#
#   shot <name> steps <n> frames <n> hash <hex>
#
# Two recordings of the same shot on the same build print the same hash.

const DEFAULT_SHOT := "res://look/shots/showcase.json"

var _shot := {}
var _inputs: Array = []
var _next_input := 0
var _keys: Array = []
var _frame := 0
var _end_step := 0
var _camera: Camera3D
var _room: Object
var _player: Object


func _initialize() -> void:
    var args := OS.get_cmdline_user_args()
    var path := args[0] if args.size() > 0 else DEFAULT_SHOT
    var text := FileAccess.get_file_as_string(path)
    var parsed: Variant = JSON.parse_string(text)
    if typeof(parsed) != TYPE_DICTIONARY:
        push_error("movie: cannot read shot file %s" % path)
        quit(1)
        return
    _shot = parsed
    _end_step = int(_shot["end_step"])
    _keys = _shot["camera"]
    _inputs = _shot["inputs"]
    # Events must reach the key state at once, not at the end of the frame.
    Input.use_accumulated_input = false

    root.add_child((load("res://main.tscn") as PackedScene).instantiate())
    _room = root.find_child("Room", true, false)
    _player = root.find_child("Player", true, false)
    _camera = Camera3D.new()
    _camera.fov = float(_keys[0].get("fov", 75.0))
    root.add_child(_camera)


# Runs before the nodes' physics processes in the same tick, so the key state is in place when
# PlayerView reads it and queues the input for the step the room is about to take.
func _physics_process(_delta: float) -> bool:
    var step := _room.step_count() as int
    while _next_input < _inputs.size() and int(_inputs[_next_input]["step"]) <= step:
        _deliver(_inputs[_next_input])
        _next_input += 1
    return false


func _process(_delta: float) -> bool:
    _frame += 1
    if _frame == 1:
        # The room's scene finishes its _ready after _initialize: its player camera becomes
        # current. Take that back; the shot's camera is the picture.
        _camera.make_current()
        # The status text carries the state hash, which would make frames differ between runs.
        var hud := root.get_node_or_null("Main/HUD") as CanvasLayer
        if hud != null:
            hud.visible = false
    var step := _room.step_count() as int
    _place_camera(step)
    if step >= _end_step:
        print("shot %s steps %d frames %d hash %s" % [_shot.get("name", "?"), step, _frame, _room.state_hash()])
        quit()
        return true
    return false


func _deliver(input: Dictionary) -> void:
    if input.has("mouse"):
        var motion := InputEventMouseMotion.new()
        var rel := Vector2(float(input["mouse"][0]), float(input["mouse"][1]))
        motion.relative = rel
        motion.screen_relative = rel
        Input.parse_input_event(motion)
        return
    var name := String(input.get("press", input.get("release", "")))
    var code := OS.find_keycode_from_string(name)
    if code == KEY_NONE:
        push_error("movie: unknown key '%s' at step %d" % [name, int(input["step"])])
        return
    var key := InputEventKey.new()
    key.keycode = code
    key.physical_keycode = code
    key.pressed = input.has("press")
    Input.parse_input_event(key)


func _place_camera(step: int) -> void:
    var i := 0
    while i + 1 < _keys.size() and int(_keys[i + 1]["step"]) <= step:
        i += 1
    var a: Dictionary = _keys[i]
    var b: Dictionary = _keys[mini(i + 1, _keys.size() - 1)]
    var t := 0.0
    if b != a:
        var span := float(int(b["step"]) - int(a["step"]))
        t = clampf(float(step - int(a["step"])) / span, 0.0, 1.0)
        t = smoothstep(0.0, 1.0, t)
    var feet := _character_feet()
    _camera.global_position = _point(a["eye"], feet).lerp(_point(b["eye"], feet), t)
    _camera.fov = lerpf(float(a.get("fov", 75.0)), float(b.get("fov", 75.0)), t)
    _camera.look_at(_point(a["look"], feet).lerp(_point(b["look"], feet), t))


# A camera point is [x, y, z] in the room, or {"character": [x, y, z]}: an offset from the
# character's feet, so the camera can follow the character.
func _point(spec: Variant, feet: Vector3) -> Vector3:
    if typeof(spec) == TYPE_DICTIONARY:
        var o: Array = spec["character"]
        return feet + Vector3(o[0], o[1], o[2])
    return Vector3(spec[0], spec[1], spec[2])


func _character_feet() -> Vector3:
    var id := _player.call("get_character") as int
    var state := _room.call("character_state", id) as Dictionary
    return state["feet"] if state.has("feet") else Vector3.ZERO
