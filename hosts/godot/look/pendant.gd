extends Node3D

@export var enamel := Color("215850")
@export var brass := Color("d5a25b")
@export var glass := Color("fff2d9")
@export var ceiling_height := 2.5
@export var glow := 3.1
@export var source_radius := 0.056
var light: OmniLight3D
var opal: StandardMaterial3D


func finish(tint: Color, metal: float, rough: float) -> StandardMaterial3D:
    var mat := StandardMaterial3D.new()
    mat.albedo_color = tint
    mat.metallic = metal
    mat.roughness = rough
    return mat


# Turn a section from top to bottom. Each pair is radius and elevation in mm.
func turn(parent: Node3D, label: String, mat: Material, section: Array, flutes := 0) -> void:
    var mesh := SurfaceTool.new()
    mesh.begin(Mesh.PRIMITIVE_TRIANGLES)
    var sides := maxi(64, flutes * 6)
    for row in section.size():
        var profile: Vector2 = section[row]
        for i in sides:
            var angle := TAU * i / sides
            var relief := cos(angle * flutes) if flutes else 0.0
            var radius := profile.x * (1.0 + relief * 0.017)
            if flutes:
                # More glass at the crown and finial softens the core light.
                var distance := (profile.y + 30.0) / 50.0
                var transmission := (0.79 + relief * 0.13) * (1.0 - 0.7 * distance * distance)
                mesh.set_uv(Vector2(clampf(transmission, 0.05, 0.98), 0.5))
            mesh.add_vertex(Vector3(radius * cos(angle), profile.y, radius * sin(angle)) * 0.001)
            if row > 0:
                var a := (row - 1) * sides + i
                var b := (row - 1) * sides + (i + 1) % sides
                for index in [a, a + sides, b, b, a + sides, b + sides]:
                    mesh.add_index(index)
    mesh.generate_normals()
    var item := MeshInstance3D.new()
    item.name = label
    item.mesh = mesh.commit()
    item.material_override = mat
    # The source is enclosed by the glass. Keep it from shadowing its own light.
    item.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
    parent.add_child(item)


func _ready() -> void:
    var room := get_node("../Room") as SimRoom
    var lamp := room.prop_node("ceiling_lamp")
    if not lamp:
        set_process(false)
        return
    light = lamp.get_node("ceiling_lamp_light") as OmniLight3D
    light.light_size = source_radius
    for child in lamp.get_children():
        if child is MeshInstance3D:
            child.hide()
    var paint := finish(enamel, 0.12, 0.28)
    paint.clearcoat_enabled = true
    paint.clearcoat = 0.7
    var trim := finish(brass, 0.72, 0.26)
    var ivory := finish(glass, 0.08, 0.38)
    opal = finish(glass, 0.0, 0.31)
    var gradient := Gradient.new()
    gradient.colors = PackedColorArray([Color("572909"), Color("ffe1a7"), Color("fff6df")])
    gradient.offsets = PackedFloat32Array([0.0, 0.78, 1.0])
    var transmission := GradientTexture1D.new()
    transmission.gradient = gradient
    opal.emission_texture = transmission
    opal.emission = Color.BLACK
    global_position = lamp.global_position
    global_position.y = ceiling_height
    turn(self, "Rose", paint, [Vector2(56, 0), Vector2(56, -6), Vector2(53, -9),
        Vector2(42, -10), Vector2(31, -19), Vector2(16, -22), Vector2(1, -22)])
    turn(self, "Ferrule", trim, [Vector2(19, -20), Vector2(19, -25), Vector2(15, -29), Vector2(1, -29)])
    turn(lamp, "Socket", trim, [Vector2(1, 80), Vector2(21, 80), Vector2(23, 77),
        Vector2(23, 71), Vector2(20, 70), Vector2(20, 58), Vector2(32, 54)])
    turn(lamp, "Enamel", paint, [Vector2(18, 61), Vector2(34, 61), Vector2(38, 59),
        Vector2(40, 52), Vector2(47, 45), Vector2(72, 35), Vector2(96, 24),
        Vector2(112, 13), Vector2(118, 6), Vector2(118, 2)])
    turn(lamp, "RolledRim", trim, [Vector2(116, 6), Vector2(120, 5),
        Vector2(120, 1), Vector2(118, -1), Vector2(114, 0)])
    turn(lamp, "Lining", ivory, [Vector2(117, 1), Vector2(107, 11),
        Vector2(85, 21), Vector2(45, 30)])
    turn(lamp, "Opal", opal, [Vector2(50, 28), Vector2(68, 7), Vector2(73, -9),
        Vector2(73, -25), Vector2(69, -39), Vector2(56, -54),
        Vector2(38, -64), Vector2(16, -69), Vector2(5, -70)], 32)
    turn(lamp, "Finial", trim, [Vector2(14, -67), Vector2(14, -71),
        Vector2(8, -73), Vector2(6, -78), Vector2(0, -79)])
    _process(0.0)


func _process(_delta: float) -> void:
    opal.emission_enabled = light.is_visible_in_tree() and light.light_energy > 0.0
    opal.emission_energy_multiplier = glow * light.light_energy
