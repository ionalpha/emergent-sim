extends SceneTree
# Captures screenshots of the room from fixed viewpoints and prints frame times.
#
#   Godot --path hosts/godot --resolution 1280x720 -s res://tools/capture.gd -- <output prefix>
#
# Writes <prefix>_window.png, <prefix>_back.png, <prefix>_door.png, <prefix>_kitchen.png, <prefix>_corner.png, <prefix>_ceiling.png,
# <prefix>_floor.png and <prefix>_heat_overlay.png
# (the door view with the heat overlay on) and prints one line:
#   frames <n> mean_ms <x> p95_ms <x> max_ms <x>
# Godot writes no timestamp or text chunks; `python -I tools/media/strip_png.py <png>...` removes
# any that a future version adds, and is what to run before publishing a picture.
# Vsync is off, so the frame time is the cost of drawing, not the monitor's refresh interval.
# Needs a window and a graphics device; it does not work with --headless.

const WARMUP_FRAMES := 180      # lets SDFGI cascades and the light probes settle
const MEASURE_FRAMES := 300
const SETTLE_FRAMES := 20       # between moving the camera and taking a picture

# name, camera position (m), point looked at (m), heat overlay shown
const VIEWS := [
    ["window", Vector3(0.6, 1.5, 1.5), Vector3(4.0, 1.4, 1.5), false],
    ["back", Vector3(2.0, 1.6, 2.8), Vector3(2.0, 1.0, 0.0), false],
    ["door", Vector3(1.2, 1.6, 0.4), Vector3(3.0, 1.0, 3.0), false],
    ["kitchen", Vector3(2.0, 1.5, 1.7), Vector3(3.15, 0.9, 0.3), false],
    ["corner", Vector3(1.1, 1.35, 1.85), Vector3(0, 1.35, 3), false],
    ["ceiling", Vector3(1.1, 1.35, 1.85), Vector3(0, 2.36, 3), false],
    ["floor", Vector3(1.1, 1.35, 1.85), Vector3(0, 0.14, 3), false],
    ["heat_overlay", Vector3(1.2, 1.6, 0.4), Vector3(3.0, 1.0, 3.0), true],
]

var _prefix := "capture"
var _frame := 0
var _times: Array[float] = []
var _camera: Camera3D
var _view := -1
var _view_start := 0
var _last_usec := 0


func _initialize() -> void:
    var args := OS.get_cmdline_user_args()
    if args.size() > 0:
        _prefix = args[0]
    DisplayServer.window_set_vsync_mode(DisplayServer.VSYNC_DISABLED)
    root.add_child((load("res://main.tscn") as PackedScene).instantiate())


func _process(_delta: float) -> bool:
    _frame += 1
    var now := Time.get_ticks_usec()
    var delta := float(now - _last_usec) / 1e6 if _last_usec > 0 else 0.0
    _last_usec = now
    if _frame == WARMUP_FRAMES:
        _camera = Camera3D.new()
        _camera.fov = root.get_camera_3d().fov
        root.add_child(_camera)
        _aim(0)
        _camera.make_current()
        _view = 0
        _view_start = _frame
    if _frame > WARMUP_FRAMES and _view == 0 and _times.size() < MEASURE_FRAMES:
        _times.append(delta * 1000.0)
    if _view >= 0 and _times.size() >= MEASURE_FRAMES and _frame - _view_start >= SETTLE_FRAMES:
        _save(VIEWS[_view][0])
        _view += 1
        if _view >= VIEWS.size():
            _report()
            quit()
            return true
        _aim(_view)
        _view_start = _frame
    return false


func _aim(i: int) -> void:
    _camera.global_position = VIEWS[i][1]
    _camera.look_at(VIEWS[i][2])
    # Press H as a player would, so the help text on screen matches the overlay.
    if (root.find_child("Room", true, false) as Object).call("get_heat_overlay") != VIEWS[i][3]:
        var key := InputEventKey.new()
        key.physical_keycode = KEY_H
        key.keycode = KEY_H
        key.pressed = true
        root.push_input(key)


func _save(view_name: String) -> void:
    var img := root.get_viewport().get_texture().get_image()
    img.save_png("%s_%s.png" % [_prefix, view_name])


func _report() -> void:
    var sorted := _times.duplicate()
    sorted.sort()
    var sum := 0.0
    for t in _times:
        sum += t
    print("frames %d mean_ms %.2f p95_ms %.2f max_ms %.2f" % [
        _times.size(), sum / _times.size(), sorted[int(sorted.size() * 0.95)], sorted[-1]])
