extends SceneTree


func _initialize() -> void:
    call_deferred("_check")


func _check() -> void:
    var scene := (load("res://main.tscn") as PackedScene).instantiate()
    root.add_child(scene)
    await process_frame
    var air = scene.get_node("Air")
    var room := scene.get_node("Room") as SimRoom
    var bodies := 0
    for child in room.get_children():
        if child.has_meta("air_half_size"):
            bodies += 1
    assert(bodies >= 6)
    assert(air._fans.size() == 1)
    var fan = air._fans[0]
    var initial: Basis = fan._rotor.basis
    var saw_wake := false
    var swept := false
    var recovered := false
    var smoke_moved := false
    while room.step_count() < 200:
        await physics_frame
        var original = room.state_hash()
        var source := room.air_wake(0)
        if not source.is_empty() and not saw_wake:
            assert(room.air_velocity(source.start).length() > 0.0)
            assert(room.air_velocity(Vector3(10, 10, 10)) == Vector3.ZERO)
            if air._forward:
                var wake: Node3D = air._wakes[air._next]
                air._stamp(source.start, source.motion, source.half_size)
                assert(wake.get_child(0).material.density < 0)
                assert(wake.get_child(1).material.density > 0)
                air._stamp_time = -2.0
                air._process(air.wake_seconds)
                assert(not wake.visible)
            saw_wake = true
        var step := room.step_count()
        if step == 90 or step == 180:
            air._process(0.0)
            var pose := room.fan_pose(0)
            var axis: Vector3 = -fan._head.global_basis.z
            assert(axis.is_equal_approx(pose.axis))
            assert(not fan._rotor.basis.is_equal_approx(initial))
            var lean: Vector3 = air._fire.get_shader_parameter("lean")
            if step == 90:
                swept = lean.x < -0.025
            else:
                recovered = lean.is_zero_approx()
        if step > 90:
            for puff in air._puffs:
                if puff.position.x < -0.095:
                    smoke_moved = true
        assert(air._light.light_energy > 0)
        assert(room.state_hash() == original)
    assert(saw_wake and swept and recovered and smoke_moved)
    print("air response passed, volumetrics ", air._forward)
    quit()
