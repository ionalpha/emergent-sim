extends Node3D

var _head := Node3D.new()
var _rotor := Node3D.new()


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


func _ready() -> void:
    var enamel := _finish("246660", 0.36)
    var brass := _finish("d79c50", 0.75)
    var wire := _finish("393a38", 0.68)
    _drum(self, 0.093, 0.018, Vector3.DOWN * 0.181, enamel)
    _drum(self, 0.016, 0.17, Vector3.DOWN * 0.09, brass)
    add_child(_head)
    _drum(_head, 0.046, 0.092, Vector3.BACK * 0.046, enamel).rotation.x = PI / 2
    _head.add_child(_rotor)
    _drum(_rotor, 0.026, 0.043, Vector3.ZERO, brass).rotation.x = PI / 2
    var blade := SphereMesh.new()
    blade.radius = 0.032
    blade.height = 0.113
    blade.radial_segments = 16
    blade.rings = 6
    for i in 3:
        var angle := TAU * i / 3.0
        var vane := _part(_rotor, blade, Vector3.UP.rotated(Vector3.BACK, angle) * 0.068, brass)
        vane.basis = Basis(Vector3.BACK, angle) * Basis(Vector3.UP, 0.38)
        vane.scale.z = 0.105
    var hoop := TorusMesh.new()
    hoop.outer_radius = 0.136
    hoop.inner_radius = 0.128
    hoop.rings = 48
    hoop.ring_segments = 8
    for side in [-1, 1]:
        _part(_head, hoop, Vector3.BACK * (0.027 * side), enamel).rotation.x = PI / 2
    var grille := BoxMesh.new()
    grille.size = Vector3(0.002, 0.265, 0.002)
    for i in 8:
        _part(_head, grille, Vector3.FORWARD * 0.027, wire).rotation.z = PI * i / 8.0
    _drum(_head, 0.022, 0.012, Vector3.FORWARD * 0.03, enamel).rotation.x = PI / 2


func pose(state: Dictionary) -> void:
    global_position = state.hub
    _head.basis = Basis.looking_at(state.axis, Vector3.UP)
    _rotor.rotation.z = TAU * state.turns
