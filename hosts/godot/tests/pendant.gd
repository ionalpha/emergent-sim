extends SceneTree


func _initialize() -> void:
    run.call_deferred()


func run() -> void:
    var failed := false
    for id in ["room", "net"]:
        var scene := (load("res://main.tscn") as PackedScene).instantiate()
        var room := scene.get_node("Room") as SimRoom
        room.scene_id = id
        root.add_child(scene)
        await physics_frame
        await process_frame
        var lamp := room.prop_node("ceiling_lamp")
        if not lamp or lamp.global_position.distance_to(Vector3(2, 2.12, 1.5)) > 0.01:
            push_error("%s pendant must hang under the centre of the 4 by 3 m ceiling" % id)
            failed = true
        if lamp:
            var diffuser := lamp.get_node_or_null("Opal") as MeshInstance3D
            var light := lamp.get_node("ceiling_lamp_light") as OmniLight3D
            if not diffuser or not diffuser.is_visible_in_tree() or lamp.get_node("Bulb").visible:
                push_error("%s needs an opal diffuser in place of the exposed bulb" % id)
                failed = true
            elif not diffuser.get_aabb().has_point(light.position):
                push_error("The light source must sit inside the diffuser")
                failed = true
            else:
                light.hide()
                await process_frame
                await process_frame
                if (diffuser.material_override as StandardMaterial3D).emission_enabled:
                    push_error("The opal glass still glows with the lamp off")
                    failed = true
        scene.queue_free()
        await process_frame
    quit(1 if failed else 0)
