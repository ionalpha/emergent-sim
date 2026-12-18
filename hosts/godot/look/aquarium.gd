extends Node3D

@onready var room: SimRoom = $"../Room"
var water: MeshInstance3D
var stream: MeshInstance3D
var pool: MeshInstance3D
var dial: Label3D
var tap: Vector3
var film := ShaderMaterial.new()
var film_map: ImageTexture
var last_update := -1
var panels: Array[ShaderMaterial] = []
@onready var sun: DirectionalLight3D = $"../Sun"

func timber(tint: Color) -> ShaderMaterial:
    var mat := ShaderMaterial.new()
    mat.shader = preload("res://look/cabinet.gdshader")
    mat.set_shader_parameter("oak", tint)
    mat.set_shader_parameter("tank_center", Vector2(global_position.x, global_position.y))
    panels.append(mat)
    return mat


func solid(color: Color, roughness: float) -> StandardMaterial3D:
    var mat := StandardMaterial3D.new()
    mat.albedo_color = color
    mat.roughness = roughness
    return mat


func box(size: Vector3, at: Vector3, mat: Material) -> MeshInstance3D:
    var item := MeshInstance3D.new()
    var shape := BoxMesh.new()
    shape.size = size
    item.mesh = shape
    item.position = at
    item.material_override = mat
    add_child(item)
    return item


func _ready() -> void:
    var body := room.prop_node("aquarium")
    if not body:
        set_process(false)
        return
    body.hide()
    global_transform = body.global_transform
    var trim := solid(Color("263538"), 0.27)
    var brass := solid(Color("ba9460"), 0.24)
    var cabinet := room.prop_node("aquarium_cabinet")
    if cabinet:
        var center := to_local(cabinet.global_position)
        var wood := timber(Color("82583d"))
        var inset := timber(Color("67442f"))
        # Keep the pine top exposed. Only the outside edges need a lip.
        for side in [-1.0, 1.0]:
            box(Vector3(0.01, 0.028, 0.38), center + Vector3(side * 0.385, 0.406, 0), wood)
            box(Vector3(0.78, 0.028, 0.006), center + Vector3(0, 0.406, side * 0.193), wood)
        box(Vector3(0.764, 0.061, 0.384), center + Vector3(0, -0.389, 0), trim)
        for side in [-1.0, 1.0]:
            var door := center + Vector3(side * 0.187, 0.018, 0.193)
            box(Vector3(0.367, 0.723, 0.009), door, wood)
            box(Vector3(0.307, 0.659, 0.004), door + Vector3(0, 0, 0.006), inset)
            box(Vector3(0.009, 0.093, 0.016), door + Vector3(-side * 0.134, 0.231, 0.015), brass)
    var glass := ShaderMaterial.new()
    glass.shader = preload("res://look/aquarium.gdshader")
    glass.set_shader_parameter("thickness", 0.12)
    glass.set_shader_parameter("bend", 0.006)
    glass.render_priority = 1
    var liquid := glass.duplicate() as ShaderMaterial
    liquid.set_shader_parameter("thickness", 0.72)
    liquid.set_shader_parameter("bend", 0.032)
    liquid.render_priority = 0
    box(Vector3(0.48, 0.012, 0.25), Vector3(0, -0.134, 0), trim)
    for sign_x in [-1.0, 1.0]:
        box(Vector3(0.005, 0.27, 0.25), Vector3(sign_x * 0.2375, 0, 0), glass)
        box(Vector3(0.009, 0.009, 0.25), Vector3(sign_x * 0.235, 0.135, 0), trim)
        for sign_z in [-1.0, 1.0]:
            box(Vector3(0.006, 0.27, 0.006), Vector3(sign_x * 0.237, 0, sign_z * 0.122), trim)
        box(Vector3(0.47, 0.27, 0.005), Vector3(0, 0, sign_x * 0.1225), glass)
        box(Vector3(0.48, 0.009, 0.009), Vector3(0, 0.135, sign_x * 0.12), trim)
    for mark in 13:
        box(Vector3(0.012 if mark % 5 else 0.023, 0.0016, 0.002),
            Vector3(-0.205, -0.11 + mark * 0.02, 0.126), brass)
    water = box(Vector3(0.469, 1, 0.239), Vector3.ZERO, liquid)
    tap = Vector3(room.measure("tap_x_mm"), room.measure("tap_y_mm"), room.measure("tap_z_mm")) * 0.001
    var reach := tap.z - 0.125
    if reach <= 0.0:
        set_process(false)
        push_warning("Aquarium needs an external tap for the floor film")
        return
    box(Vector3(0.022, 0.018, reach), tap - Vector3(0, 0, reach * 0.5), brass)
    box(Vector3(0.023, 0.026, 0.024), tap, brass)
    stream = box(Vector3(0.006, 1, 0.006), tap, liquid)
    stream.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
    var pitch := room.measure("film_pitch_mm") * 0.001
    var patch := PlaneMesh.new()
    patch.size = Vector2(24, 16) * pitch
    pool = MeshInstance3D.new()
    pool.mesh = patch
    pool.position = Vector3(tap.x - pitch * 0.5, 0.001 - global_position.y, tap.z + pitch * 6.5)
    pool.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
    film.shader = preload("res://look/film.gdshader")
    film.set_shader_parameter("cabinet_z", cabinet.global_position.z + 0.2 if cabinet else global_position.z)
    film.set_shader_parameter("patch_size", patch.size)
    film.set_shader_parameter("impact", Vector2(12.5 / 24.0, 1.5 / 16.0))
    pool.material_override = film
    pool.visible = false
    add_child(pool)
    box(Vector3(0.23, 0.035, 0.006), Vector3(-0.005, -0.109, 0.13), trim)
    dial = Label3D.new()
    dial.position = Vector3(-0.005, -0.109, 0.134)
    dial.pixel_size = 0.00044
    dial.font_size = 24
    dial.modulate = Color("cdf9dc")
    add_child(dial)


func _process(_dt: float) -> void:
    if not room.world_ok():
        return
    var height := room.measure("tank_um") / 1000000.0
    water.visible = height > 0
    water.scale.y = maxf(0.0001, height)
    water.position.y = -0.128 + height * 0.5
    var flow := room.measure("tank_leak_mg")
    stream.visible = flow > 0
    var width := clampf(sqrt(maxf(flow, 0.0) / 960.0), 0.05, 1.5)
    var drop := maxf(0.001, global_position.y + tap.y - room.measure("tank_hit_mm") * 0.001)
    stream.position = tap - Vector3.UP * drop * 0.5
    stream.scale = Vector3(width, drop, width)
    var tick := room.step_count()
    for mat in panels:
        mat.set_shader_parameter("time_s", tick / 60.0)
        mat.set_shader_parameter("wet_height", height)
        mat.set_shader_parameter("agitation", width * 0.35 if flow > 0 else 0.0)
        mat.set_shader_parameter("sun_angle", sun.global_basis.z.z)
        mat.set_shader_parameter("sun_strength", minf(sun.light_energy * maxf(sun.global_basis.z.y, 0), 1.0) if sun.visible else 0.0)
    pool.visible = room.measure("tank_pool_mg") > 0
    if pool.visible:
        film.set_shader_parameter("time_s", tick / 60.0)
        film.set_shader_parameter("flow", width if flow > 0 and room.measure("tank_hit_mm") == 0 else 0.0)
        if last_update < 0 or tick - last_update >= 3:
            var img := Image.create_from_data(24, 16, false, Image.FORMAT_R8, room.floor_film())
            if film_map == null:
                film_map = ImageTexture.create_from_image(img)
                film.set_shader_parameter("film", film_map)
            else:
                film_map.update(img)
            last_update = tick
    if height <= 0:
        dial.text = "EMPTY"
        return
    dial.text = "%.1f C   O2 %.2f mg/L   %.2f kPa" % [room.measure("water_mc:aquarium") / 1000.0,
        room.measure("tank_oxygen_ug_l") / 1000.0, room.measure("tank_pa") / 1000.0]
