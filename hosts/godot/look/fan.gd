extends RefCounted

# Dresses the three simulated bodies of the desk fan (fan_base, fan_head, fan_rotor) with
# procedural meshes. Each part is a child of its body's node, so it moves exactly as the physics
# moves that body: the stand when knocked, the head as its motor sweeps it, the blades as the rotor
# spins up, coasts or jams. Nothing here animates; the frames are the bodies' own (forward is -X).

var _head: Node3D
var _rotor: Node3D


func _part(parent: Node3D, shape: Mesh, at: Vector3, finish: Material) -> MeshInstance3D:
    var part := MeshInstance3D.new()
    part.mesh = shape
    part.material_override = finish
    part.position = at
    parent.add_child(part)
    return part


func _finish(color: String, metal: float) -> StandardMaterial3D:
    var surface := StandardMaterial3D.new()
    surface.albedo_color = Color(color)
    surface.metallic = metal
    surface.roughness = 0.32
    return surface


func _drum(parent: Node3D, radius: float, height: float, at: Vector3, finish: Material) -> MeshInstance3D:
    var shape := CylinderMesh.new()
    shape.top_radius = radius
    shape.bottom_radius = radius
    shape.height = height
    shape.radial_segments = 24
    return _part(parent, shape, at, finish)


# The body's own box stays in the scene for picking and the air wake list; only its mesh is hidden.
func _dress(body: Node3D) -> Node3D:
    for child in body.get_children():
        if child is MeshInstance3D:
            child.visible = false
    var parts := Node3D.new()
    parts.name = "FanParts"
    body.add_child(parts)
    return parts


# Finds the three bodies in `room` and dresses them. False if the scene has no such fan.
func attach(room: SimRoom) -> bool:
    var base_body := room.prop_node("fan_base")
    var head_body := room.prop_node("fan_head")
    var rotor_body := room.prop_node("fan_rotor")
    if base_body == null or head_body == null or rotor_body == null:
        return false
    var enamel := _finish("246660", 0.36)
    var brass := _finish("d79c50", 0.75)
    var wire := _finish("393a38", 0.68)

    # Base: centre of a 0.14 m box; the head's hinge is 0.03 m behind centre, just above the top.
    var base := _dress(base_body)
    _drum(base, 0.075, 0.018, Vector3(0.0, -0.061, 0.0), enamel)
    _drum(base, 0.016, 0.127, Vector3(-0.03, 0.0115, 0.0), brass)

    # Head: the motor housing behind the rotor, the neck down to the hinge, and the cage around the
    # rotor, whose centre is 0.07 m ahead (-X) of the head's.
    _head = _dress(head_body)
    _drum(_head, 0.046, 0.092, Vector3(0.01, 0.0, 0.0), enamel).rotation.z = PI / 2
    _drum(_head, 0.014, 0.03, Vector3(0.0, -0.035, 0.0), brass)
    var hoop := TorusMesh.new()
    hoop.outer_radius = 0.136
    hoop.inner_radius = 0.128
    hoop.rings = 48
    hoop.ring_segments = 8
    for side in [-1, 1]:
        _part(_head, hoop, Vector3(-0.07 + 0.027 * side, 0.0, 0.0), enamel).rotation.z = PI / 2
    var grille := BoxMesh.new()
    grille.size = Vector3(0.002, 0.265, 0.002)
    for i in 8:
        _part(_head, grille, Vector3(-0.097, 0.0, 0.0), wire).rotation.x = PI * i / 8.0
    _drum(_head, 0.022, 0.012, Vector3(-0.1, 0.0, 0.0), enamel).rotation.z = PI / 2

    # Rotor: hub and three vanes in its own y-z plane; it turns about its x axis.
    _rotor = _dress(rotor_body)
    _drum(_rotor, 0.026, 0.043, Vector3.ZERO, brass).rotation.z = PI / 2
    var blade := SphereMesh.new()
    blade.radius = 0.032
    blade.height = 0.113
    blade.radial_segments = 16
    blade.rings = 6
    for i in 3:
        var angle := TAU * i / 3.0
        var vane := _part(_rotor, blade, Vector3.UP.rotated(Vector3.RIGHT, angle) * 0.068, brass)
        vane.basis = Basis(Vector3.RIGHT, angle) * Basis(Vector3.UP, 0.38)
        vane.scale.x = 0.105
    return true


# The way the air leaves the rotor, as drawn this frame.
func outlet() -> Vector3:
    return -_rotor.global_basis.x.normalized()
