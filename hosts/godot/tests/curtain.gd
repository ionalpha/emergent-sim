extends SceneTree


func _initialize() -> void:
    call_deferred("_check")


func _check() -> void:
    var scene := (load("res://main.tscn") as PackedScene).instantiate()
    var room := scene.get_node("Room") as SimRoom
    room.scene_id = "net"
    root.add_child(scene)
    await process_frame
    await process_frame
    var panels := get_nodes_in_group("net_curtains")
    print("visible curtain panels ", panels.size())
    assert(panels.size() == 1)
    var mesh := panels[0] as MeshInstance3D
    assert(mesh.is_visible_in_tree())
    var material := mesh.material_override as ShaderMaterial
    var points: PackedVector3Array = material.get_shader_parameter("points")
    assert(points.size() == 102)
    assert(points[0].y > 2.1 and points[101].y > 1.7)
    assert(points[0].x > 3.86 and points[0].x < 3.99)
    assert(room.prop_node("blind_slat") != null and room.world_ok())
    print("curtain mesh passed")
    quit()
