extends Node3D

@onready var room := get_node("../Room") as SimRoom
var panels: Array[ShaderMaterial] = []


func _ready() -> void:
    var grid := PlaneMesh.new()
    grid.subdivide_width = 63
    grid.subdivide_depth = 14
    while true:
        var points := room.curtain_points(panels.size(), false)
        if points.is_empty():
            break
        var fabric := ShaderMaterial.new()
        fabric.shader = load("res://look/net.gdshader")
        fabric.set_shader_parameter("points", points)
        var panel := MeshInstance3D.new()
        panel.mesh = grid
        panel.material_override = fabric
        var bounds := AABB(points[0], Vector3.ZERO)
        for point in points:
            bounds = bounds.expand(point)
        panel.custom_aabb = bounds.grow(points[0].distance_to(points[85]) * 1.2)
        panel.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
        add_child(panel)
        panel.add_to_group("net_curtains")
        panels.append(fabric)
    set_physics_process(not panels.is_empty())


func _physics_process(_dt: float) -> void:
    for i in panels.size():
        var points := room.curtain_points(i, true)
        if not points.is_empty():
            panels[i].set_shader_parameter("points", points)
