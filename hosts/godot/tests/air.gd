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
    assert(air._fan != null)
    var fan = air._fan
    var initial: Basis = fan._rotor.global_basis
    var saw_wake := false
    var swept := false
    var recovered := false
    var smoke_moved := false
    var particles := air.get_node_or_null("FlameParticles") as MultiMeshInstance3D
    var carried := false
    var settled := false
    var tilted := false
    var spun := false
    while room.step_count() < 480:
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
        # The fan's parts ride on the simulated bodies: the drawn outlet is the jet's direction, and
        # the blades turn because the rotor body turns.
        var pose := room.fan_pose(0)
        assert(fan.outlet().dot(pose.axis) > 0.99)
        if not fan._rotor.global_basis.is_equal_approx(initial):
            spun = true
        # The head starts aimed at the candle with the rotor at rest; the flame leans once the rotor
        # is up to speed and the jet is on it, and stands up again when the sweep carries the jet off.
        air._process(0.0)
        # Slow blades are drawn solid; at full speed they read as their swept disc.
        if step < 10:
            assert(fan._disc_finish.albedo_color.a == 0.0)
        if step > 300:
            assert(fan._disc_finish.albedo_color.a > 0.3 and fan._blade_finish.albedo_color.a < 0.5)
        var lean: Vector3 = air._fire.get_shader_parameter("lean")
        if lean.x < -0.025:
            swept = true
        elif swept and lean.is_zero_approx():
            recovered = true
        if particles:
            var batch := particles.multimesh
            assert(batch.instance_count > 0 and batch.instance_count <= 64)
            var center := Vector3.ZERO
            for i in batch.instance_count:
                # The headless rendering server discards instance buffers.
                var offset: Vector3 = air._offsets[i]
                if DisplayServer.get_name() != "headless":
                    offset = batch.get_instance_transform(i).origin - air._wick
                assert(offset.is_finite() and offset.length() < 0.16)
                center += offset
            center /= batch.instance_count
            if lean.x < -0.025 and center.x < -0.012:
                carried = true
            if carried and lean.is_zero_approx() and absf(center.x) < 0.005:
                settled = true
        if step > 90:
            for puff in air._puffs:
                if puff.position.x < -0.095:
                    smoke_moved = true
                if air._forward:
                    var fog := puff.get_child(0) as FogVolume
                    if fog.material.density > 0.01 and fog.basis.y.normalized().x < -0.25:
                        tilted = true
        assert(air._light.light_energy > 0)
        assert(room.state_hash() == original)
    assert(saw_wake and spun and swept and recovered and smoke_moved)
    if not (carried and settled and (tilted or not air._forward)):
        push_error("Expected flame transport, recovery and Forward+ plume tilt. Got %s" %
            [[carried, settled, tilted, air._forward]])
        quit(1)
        return

    # R at the counter pulls the plug: the rotor coasts down. R again carries the plug back in.
    assert(room.plug_state() == 1)
    var cook := room.add_character(Vector3(3.6, 0.05, 1.0))
    var running: float = absf(room.fan_pose(0).rotor_rad_s)
    assert(room.toggle_plug(cook))
    var pulled_at := room.step_count()
    while room.step_count() < pulled_at + 2:
        await physics_frame
    assert(room.plug_state() == 0)
    while room.step_count() < pulled_at + 300:
        await physics_frame
    assert(absf(room.fan_pose(0).rotor_rad_s) < 0.5 * running)
    assert(room.toggle_plug(cook))
    var seated_at := room.step_count()
    while room.plug_state() != 1 and room.step_count() < seated_at + 90:
        await physics_frame
    assert(room.plug_state() == 1)
    print("air response passed, volumetrics ", air._forward)
    quit()
