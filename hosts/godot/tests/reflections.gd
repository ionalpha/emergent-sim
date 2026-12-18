extends SceneTree

const Reflections = preload("res://look/reflections.gd")
var failed := false

func check(ok: bool, message: String) -> void:
    if not ok:
        push_error(message)
        failed = true

func _initialize() -> void:
    run.call_deferred()

func run() -> void:
    var scene := load("res://main.tscn").instantiate() as Node3D
    root.add_child(scene)
    var system := scene.get_node("Reflections") as Reflections
    system.set_process(false)
    var viewer := Camera3D.new()
    root.add_child(viewer)
    viewer.make_current()
    await process_frame
    if system.surfaces.size() != 2:
        push_error("Expected a pane and one backsplash")
        quit(1)
        return
    var marker := MeshInstance3D.new()
    marker.layers = 2
    viewer.set_cull_mask_value(2, false)
    marker.mesh = BoxMesh.new()
    marker.scale = Vector3.ONE * 0.12
    var paint := StandardMaterial3D.new()
    paint.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
    paint.albedo_color = Color.MAGENTA
    marker.material_override = paint
    root.add_child(marker)
    for warmup in 24:
        await RenderingServer.frame_post_draw
    for s in system.surfaces:
        var right := s.normal.cross(Vector3.UP)
        viewer.position = s.center + s.normal * 1.4 + right * 0.3
        viewer.look_at(s.center)
        check((s.camera.cull_mask & Reflections.RECEIVERS) == 0, "Recursive receiver")
        for fraction in [-0.2, 0.2]:
            var point: Vector3 = s.center - Vector3.UP * s.span.y * 0.15 + right * s.span.x * fraction
            var mirror := viewer.position - s.normal * 2.8
            marker.position = point + (point - mirror) * 0.15
            for frame in 2:
                system._process(0.1)
                var count := 0
                for other in system.surfaces:
                    if other.age == 0.0:
                        count += 1
                check(count <= 1, "More than one capture per frame")
                await RenderingServer.frame_post_draw
            var image := s.target.get_texture().get_image()
            var color := image.get_pixel(int(image.get_width() * (0.5 + fraction)), int(image.get_height() * 0.65))
            print(s.center, " ", s.camera.global_position, " aim ", s.camera.unproject_position(marker.position), " ", image.get_size(), " sample ", color, " world ", s.camera.get_world_3d() == viewer.get_world_3d())
            check(color.r > 0.7 and color.b > 0.7 and color.g < 0.3, "Misplaced marker " + str(color))
            var pixel := Vector2i(viewer.unproject_position(point))
            var reflected := root.get_texture().get_image().get_pixelv(pixel)
            s.material.set_shader_parameter("active_capture", false)
            await RenderingServer.frame_post_draw
            var bare := root.get_texture().get_image().get_pixelv(pixel)
            s.material.set_shader_parameter("active_capture", true)
            print("surface ", reflected, " bare ", bare)
            check(reflected.r + reflected.b - 2 * reflected.g > bare.r + bare.b - 2 * bare.g + 0.01,
                "Missing reflection on the final surface")
            check(is_equal_approx(s.camera.near, 1.4), "Clip at the reflector")
        viewer.look_at(viewer.position + s.normal)
        system._process(0.1)
        check(is_inf(s.age), "Hidden plane still active")
        await RenderingServer.frame_post_draw
    quit(1 if failed else 0)
