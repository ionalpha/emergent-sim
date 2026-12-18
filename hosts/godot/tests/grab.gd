extends SceneTree


func _initialize() -> void:
    Input.use_accumulated_input = false
    call_deferred("_check")


func _button(which: MouseButton, down: bool) -> void:
    var event := InputEventMouseButton.new()
    event.button_index = which
    event.pressed = down
    Input.parse_input_event(event)


func _look(pixels: float) -> void:
    var event := InputEventMouseMotion.new()
    event.screen_relative = Vector2(0, pixels)
    Input.parse_input_event(event)


func _trial(charge: int) -> float:
    var scene := (load("res://main.tscn") as PackedScene).instantiate()
    scene.get_node("Player").spawn = Vector3(3.15, 0.05, 1.6)
    root.add_child(scene)
    var room := scene.get_node("Room") as SimRoom
    while room.step_count() < 30:
        await physics_frame
    var pan := room.prop_node("pan") as Node3D
    var decor := room.get_node("SteamPlume/PanDecor")
    var water := decor.get_node("Water") as MeshInstance3D
    assert(water.mesh is CylinderMesh, "pan water must be circular")
    var rim := decor.get_node("Rim") as MeshInstance3D
    assert(rim.mesh is TorusMesh and water.mesh.top_radius <= rim.mesh.outer_radius)
    assert(PI * water.mesh.top_radius ** 2 * 0.0465 >= 0.0015)
    _look(160)
    _button(MOUSE_BUTTON_LEFT, true)
    for i in 12:
        await physics_frame
    _look(-160)
    for i in 35:
        await physics_frame
    var start := pan.global_position
    print("pan height while held ", start.y)
    assert(start.y > 1.25, "left hold must lift the pan off the hob")
    _button(MOUSE_BUTTON_RIGHT, true)
    for i in absi(charge):
        await physics_frame
    assert(pan.global_position.distance_to(start) < 0.1, "charging must keep the pan held")
    if charge < 0:
        _button(MOUSE_BUTTON_LEFT, false)
    _button(MOUSE_BUTTON_RIGHT, false)
    for i in 5:
        await physics_frame
    var distance := start.z - pan.global_position.z
    if charge < 0:
        assert(absf(distance) < 0.08 and pan.global_position.y < start.y - 0.015, "drop cancels charge")
    else:
        _button(MOUSE_BUTTON_LEFT, false)
    assert(room.world_ok())
    scene.queue_free()
    await process_frame
    await process_frame
    return distance


func _check() -> void:
    await _trial(-20)
    var tap := await _trial(0)
    var strong := await _trial(60)
    print("throw travel in five ticks ", tap, " / ", strong)
    assert(tap > 0.14 and strong > tap + 0.18)
    print("grab controls passed")
    quit()
