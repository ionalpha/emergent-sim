extends SceneTree


func _initialize() -> void:
    call_deferred("_check")


func _check() -> void:
    var scene := (load("res://main.tscn") as PackedScene).instantiate()
    root.add_child(scene)
    await process_frame
    var air = scene.get_node("Air")
    var room = scene.get_node("Room")
    var bodies := 0
    for child in room.get_children():
        if child.has_meta("air_half_size"):
            bodies += 1
    assert(bodies >= 6)
    var original = room.state_hash()
    var puff: MeshInstance3D = air._puffs[5]
    var start := puff.global_position
    var shift := Vector3.RIGHT * 0.18
    var size := Vector3.ONE * 0.12
    air.disturb(start + Vector3.UP * 2, start + Vector3.UP * 2 + shift, size, 0.05)
    assert(puff.global_position.is_equal_approx(start))
    air.disturb(start, start + shift, size, 0.05)
    assert(puff.global_position.is_equal_approx(start + shift))
    if air._forward:
        var wake: Node3D = air._wakes[1]
        air._process(0.01)
        assert(wake.get_child(0).material.density < 0)
        assert(wake.get_child(1).material.density > 0)
        air._process(air.wake_seconds)
        assert(not wake.visible)
    assert(room.state_hash() == original)
    print("air response passed, volumetrics ", air._forward)
    quit()
