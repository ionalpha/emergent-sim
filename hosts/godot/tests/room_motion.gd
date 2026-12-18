extends SceneTree

func _initialize() -> void:
    run.call_deferred()

func run() -> void:
    var shot: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://look/shots/steam.json"))
    var bad := false
    for window in shot.gif_windows:
        var stride := 0
        for segment in shot.segments:
            if segment.step <= window.from:
                stride = int(segment.steps_per_frame)
            elif segment.step < window.to and segment.steps_per_frame * shot.fps != 60:
                push_error("Time compression inside a visible fan sweep")
                bad = true
        if stride * shot.fps != 60:
            push_error("Fan runs at %sx at step %s" % [stride * shot.fps / 60.0, window.from])
            bad = true
    var scene := load("res://main.tscn").instantiate() as Node
    root.add_child(scene)
    var room := scene.get_node("Room") as SimRoom
    while room.step_count() < 320:
        await physics_frame
    var fan = scene.get_node("Air")._fan
    if absf(room.fan_pose(0).rotor_rad_s) < 30 or fan._blade_finish.albedo_color.a > 0.001:
        push_error("Fast rotor still resolves individual blades")
        bad = true
    if absf(room.prop_node("pan").global_position.y - 0.936) > 0.002:
        push_error("Expected a 50 mm deep pan seated on the hob")
        bad = true
    var wood := load("res://look/cabinet.gdshader") as Shader
    if "EMISSION" in wood.code:
        push_error("Cabinet wood emits its own water pattern")
        bad = true
    quit(1 if bad else 0)
