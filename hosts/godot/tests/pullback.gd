extends SceneTree

func _initialize() -> void:
    run.call_deferred()


func patch(image: Image, camera: Camera3D, at: Vector3) -> float:
    var center := Vector2i(camera.unproject_position(at))
    if not Rect2i(Vector2i.ZERO, image.get_size()).grow(-3).has_point(center):
        return -1.0
    var total := 0.0
    for y in range(-3, 4):
        for x in range(-3, 4):
            total += image.get_pixelv(center + Vector2i(x, y)).get_luminance()
    return total / 49.0


func run() -> void:
    var main := load("res://main.tscn").instantiate() as Node3D
    root.add_child(main)
    main.get_node("HUD").hide()
    var camera := Camera3D.new()
    root.add_child(camera)
    camera.make_current()
    # Replay the original wide zoom and the current dolly over the same patch of plaster.
    var shot: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://look/shots/aquarium.json"))
    var start: Dictionary = shot.camera[1]
    var finish: Dictionary = shot.camera[2]
    var failed := false
    for original in [true, false]:
        var eye := Vector3(2.49, 1.14, 1.075) if original else point(finish.eye)
        var target := Vector3(2.05, 0.66, 0.38) if original else point(finish.look)
        var fov := 80.0 if original else float(finish.fov)
        var previous: Array[float] = []
        var worst := 0.0
        for i in 21:
            var t := i / 20.0
            camera.position = point(start.eye).lerp(eye, t)
            camera.fov = lerpf(float(start.fov), fov, t)
            camera.look_at(point(start.look).lerp(target, t))
            for frame in (120 if i == 0 else 6):
                await RenderingServer.frame_post_draw
            var image := root.get_texture().get_image()
            var values: Array[float] = []
            for j in 6:
                var at := Vector3(1.75 + 0.075 * j, 1.155, 0.0)
                var v := patch(image, camera, at)
                if v < 0.04 or v > 0.95:
                    push_error("Wall sample outside view or exposure range at %s" % at)
                    failed = true
                values.append(v)
                if i > 0:
                    worst = maxf(worst, absf(v - previous[j]))
            previous = values
        print("Pullback original=%s peak wall luminance step %.5f" % [original, worst])
        if worst > 0.008:
            push_error("Abrupt wall illumination change during pullback")
            failed = true
    quit(1 if failed else 0)


func point(a: Array) -> Vector3:
    return Vector3(a[0], a[1], a[2])
