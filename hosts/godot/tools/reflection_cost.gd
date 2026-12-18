extends SceneTree

func _initialize() -> void:
    run.call_deferred()

func run() -> void:
    root.add_child(load("res://main.tscn").instantiate())
    var system := root.find_child("Reflections", true, false) as Node
    var camera := Camera3D.new()
    root.add_child(camera)
    camera.make_current()
    var rid := root.get_viewport_rid()
    RenderingServer.viewport_set_measure_render_time(rid, true)
    for view in [
        ["window", Vector3(0.6, 1.5, 1.5), Vector3(4, 1.4, 1.5)],
        ["counter", Vector3(3.15, 1.4, 1.5), Vector3(3.15, 1.2, 0)],
        ["moving", Vector3(2, 1.5, 1.9), Vector3(3.7, 1.3, 0.7)],
        ["away", Vector3(2, 1.5, 1.5), Vector3(0, 1.5, 2.8)]
    ]:
        camera.position = view[1]
        camera.look_at(view[2])
        var frames: Array[float] = []
        var gpu: Array[float] = []
        var last := Time.get_ticks_usec()
        var captures := 0
        var updates: Array[float] = []
        for i in 480:
            if view[0] == "moving":
                camera.position.x = 2.0 + sin(i * 0.02) * 0.3
            await RenderingServer.frame_post_draw
            var now := Time.get_ticks_usec()
            if i >= 180:
                frames.append((now - last) / 1000.0)
                for surface in system.get("surfaces"):
                    if surface.age == 0:
                        captures += 1
                        updates.append(frames.back())
                gpu.append(RenderingServer.viewport_get_measured_render_time_gpu(rid))
            last = now
        updates.sort()
        if captures:
            print(view[0], " captures ", captures, " update frame p95 ms ", updates[int(captures * 0.95)])
        frames.sort()
        gpu.sort()
        print("%s frame median/p95 %.3f/%.3f ms, main viewport GPU median %.3f ms" %
            [view[0], frames[150], frames[285], gpu[150]])
    quit()
