extends SceneTree


func _initialize() -> void:
    run.call_deferred()


# Probe the triangles that players see. A single bounding box would span the door.
func hits(faces: PackedVector3Array, start: Vector3, end: Vector3) -> bool:
    for i in range(0, faces.size(), 3):
        if Geometry3D.segment_intersects_triangle(start, end, faces[i], faces[i + 1], faces[i + 2]) != null:
            return true
    return false


func run() -> void:
    var failed := false
    for id in ["room", "net"]:
        var scene := (load("res://main.tscn") as PackedScene).instantiate()
        var room := scene.get_node("Room") as SimRoom
        room.scene_id = id
        root.add_child(scene)
        await physics_frame
        await process_frame
        var faces := PackedVector3Array()
        var pieces := room.find_children("Finish*", "MeshInstance3D", true, false)
        for node in pieces:
            var part := node as MeshInstance3D
            if part.is_visible_in_tree():
                faces.append_array(part.global_transform * part.mesh.get_faces())
        for y in [0.05, 2.47]:
            for point in [Vector3(0, y, 1.2), Vector3(4, y, 1.2), Vector3(1, y, 0), Vector3(1, y, 3)]:
                var inward := Vector3(2, y, 1.5).direction_to(point) * -0.15
                if not hits(faces, point + inward, point - inward):
                    push_error("%s missing wall finish at %s" % [id, point])
                    failed = true
        for x in [2.66, 3.0, 3.34]:
            if hits(faces, Vector3(x, 0.05, 2.8), Vector3(x, 0.05, 3.2)):
                push_error("%s skirting crosses the doorway at %s" % [id, x])
                failed = true
        for z in [0.85, 1.5, 2.15]:
            if not hits(faces, Vector3(3.93, 1.04, z), Vector3(3.93, 0.86, z)):
                push_error("%s needs a projecting sill at %s" % [id, z])
                failed = true
        if not hits(faces, Vector3(2.52, 1, 2.8), Vector3(2.52, 1, 3.2)):
            push_error("%s missing door casing" % id)
            failed = true
        if not hits(faces, Vector3(3.32, 1, 2.8), Vector3(3.32, 1, 3.2)):
            push_error("%s missing lever on the latch side" % id)
            failed = true
        for fitting in ["CabinetFronts", "CabinetPulls", "RadiatorFins", "RadiatorValves"]:
            var detail := room.find_child(fitting, true, false) as MeshInstance3D
            if not detail or not detail.is_visible_in_tree() or detail.mesh.get_faces().is_empty():
                push_error("%s missing %s" % [id, fitting])
                failed = true
        if not hits(faces, Vector3(3, 0.08, 3.12), Vector3(3, -0.01, 3.12)):
            push_error("%s threshold must cover the reveal under the door" % id)
            failed = true
        print("%s finishes: %d meshes, %d triangles" % [id, pieces.size(), faces.size() / 3])
        scene.free()
    quit(1 if failed else 0)
