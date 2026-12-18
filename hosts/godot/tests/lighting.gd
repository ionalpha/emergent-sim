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
    # Measure the actual player projection at the test's 16:9 aspect ratio.
    var player := root.get_camera_3d()
    var size := root.get_visible_rect().size
    var left := player.project_ray_normal(Vector2(0, size.y * 0.5))
    var right := player.project_ray_normal(Vector2(size.x, size.y * 0.5))
    var degrees := rad_to_deg(left.angle_to(right))
    var failed := absf(degrees - 107.51) > 0.05
    if failed:
        push_error("Expected 107.51 horizontal degrees at 16:9, got %.2f" % degrees)
    var camera := Camera3D.new()
    root.add_child(camera)
    camera.make_current()
    main.get_node("HUD").hide()
    # Hold framing fixed so a narrower lens cannot hide haze below the window.
    camera.position = Vector3(0.6, 1.5, 1.5)
    camera.look_at(Vector3(4.0, 1.4, 1.5))
    for frame in 180:
        await RenderingServer.frame_post_draw
    var window := root.get_texture().get_image()
    var pane := patch(window, Vector2i(size * Vector2(0.47, 0.53)))
    var plaster := patch(window, Vector2i(size * Vector2(0.47, 0.67)))
    print("Horizontal FOV %.2f, pane %.3f, plaster %.3f" % [degrees, pane, plaster])
    if pane - plaster < 0.33 or pane > 0.97:
        push_error("Expected window contrast of at least 0.33 without clipping, got %.3f" % (pane - plaster))
        failed = true
    # Fix the angle for this small patch even if the player default changes.
    camera.fov = 60.44
    for frame in 150:
        await RenderingServer.frame_post_draw
    var joint := root.get_texture().get_image()
    var seam := Vector2i(size * Vector2(0.28125, 0.2153))
    var edge := 0.0
    for y in range(-2, 3):
        for x in range(-2, 3):
            edge += joint.get_pixelv(seam + Vector2i(x, y)).get_luminance()
    edge /= 25.0
    var ceiling := patch(joint, seam + Vector2i(21, -12))
    print("Window wall ceiling seam %.3f, ceiling %.3f" % [edge, ceiling])
    if edge > ceiling + 0.06:
        push_error("Indirect light leaking along the ceiling above the kitchen")
        failed = true
    camera.fov = 75.0
    camera.position = Vector3(1.1, 1.35, 1.85)
    for h in [1.35, 2.36, 0.14]:
        var samples: Array[float] = []
        for yaw in [0.0, 0.52, -0.52]:
            camera.look_at(Vector3(0, h, 3))
            camera.rotate_y(yaw)
            for frame in 150:
                await RenderingServer.frame_post_draw
            var image := root.get_texture().get_image()
            if h == 2.36 and yaw == 0.0:
                # Closed ceiling above the corner. Compare the bright spot with plaster
                # on either side at the same height in this fixed 16:9 shot.
                var spot := patch(image, Vector2i(size * Vector2(0.46, 0.328)))
                var side_a := patch(image, Vector2i(size * Vector2(0.383, 0.328)))
                var side_b := patch(image, Vector2i(size * Vector2(0.534, 0.328)))
                var excess := spot - maxf(side_a, side_b)
                print("Closed ceiling excess luminance %.3f" % excess)
                if excess > 0.04:
                    push_error("Light through closed ceiling, excess %.3f exceeds 0.04" % excess)
                    failed = true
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
    # Look down through the sun shaft. Hold the lens still to separate haze
    # from the change in floor brightness as the player approaches the sill.
    camera.position = Vector3(3.18, 1.6, 1.65)
    camera.rotation = Vector3(-0.66, -PI / 2.0, 0.0)
    var air := main.get_node("Air")
    air.set_process(false)
    for frame in 60:
        await RenderingServer.frame_post_draw
    var floor_pixel := Vector2i(size * Vector2(0.5, 0.78))
    var still := patch(root.get_texture().get_image(), floor_pixel)
    for i in 10:
        air._stamp(Vector3(3.1 - i * 0.055, 0.9, 1.65), Vector3(0.03, 0, 0), Vector3(0.32, 0.9, 0.32))
    for frame in 60:
        await RenderingServer.frame_post_draw
    var moving := patch(root.get_texture().get_image(), floor_pixel)
    print("Sunlit floor before and during wake %.3f %.3f" % [still, moving])
    if absf(moving - still) > 0.03:
        push_error("Walking through the sun shaft changed floor luminance by more than 0.03")
        failed = true
    quit(1 if failed else 0)
