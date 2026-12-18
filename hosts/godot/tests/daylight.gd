extends SceneTree

func _initialize() -> void:
    run.call_deferred()

func run() -> void:
    var scene := load("res://main.tscn").instantiate() as Node
    root.add_child(scene)
    var room := scene.get_node("Room") as SimRoom
    var sun := scene.get_node("Sun") as DirectionalLight3D
    var start := sun.global_basis.z
    var tick := room.step_count()
    while room.step_count() - tick < 180:
        await physics_frame
    var degrees := rad_to_deg(start.angle_to(sun.global_basis.z))
    if degrees <= 0.001 or degrees > 0.08:
        push_error("Expected a slow daylight shift in three seconds, got %f degrees" % degrees)
        quit(1)
        return
    print("Daylight drift in three seconds ", degrees)
    quit(0)
