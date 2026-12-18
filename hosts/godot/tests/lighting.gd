extends SceneTree

func _initialize() -> void:
    run.call_deferred()

func patch(img: Image, center: Vector2i) -> float:
    var sum := 0.0
    for y in range(-6, 7):
        for x in range(-3, 4):
            sum += img.get_pixelv(center + Vector2i(x, y)).get_luminance()
    return sum / 91.0

func run() -> void:
    var main := load("res://main.tscn").instantiate() as Node3D
    root.add_child(main)
    var camera := Camera3D.new()
    root.add_child(camera)
    camera.make_current()
    main.get_node("HUD").hide()
    camera.position = Vector3(1.1, 1.35, 1.85)
    var failed := false
    for h in [1.35, 2.36, 0.14]:
        var samples: Array[float] = []
        for yaw in [0.0, 0.52, -0.52]:
            camera.look_at(Vector3(0, h, 3))
            camera.rotate_y(yaw)
            for frame in 150:
                await RenderingServer.frame_post_draw
            var image := root.get_texture().get_image()
            var values: Array[float] = []
            for d in [0.03, 0.20, 0.40]:
                var pixel := Vector2i(camera.unproject_position(Vector3(d, h, 3)))
                values.append(patch(image, pixel))
            print("height %.2f yaw %.2f seam %.3f near %.3f wall %.3f" %
                [h, yaw, values[0], values[1], values[2]])
            # A narrow contact shadow should recover steadily into the lit plaster.
            if values[0] > values[2] + 0.01 or values[0] < values[2] * 0.72:
                push_error("Bright seam or crushed contact shadow")
                failed = true
            samples.append(values[1])
        if samples.max() - samples.min() > 0.009:
            push_error("Corner changes as the view turns")
            failed = true
        if samples.min() < (0.20 if h < 0.2 else 0.225):
            push_error("Insufficient diffuse light at the wall junction")
            failed = true
    quit(1 if failed else 0)
