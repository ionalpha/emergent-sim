extends Node3D

# Only the rendered transforms cross this boundary. Never feed a wake back to SimRoom.
@export var counter_offset := Vector3(-0.41, 0.45, 0.14)
@export var flame_energy := 1.25
@export var smoke_seconds := 2.6
@export var rise_speed := 0.26
@export var smoke_density := 0.52
@export var wake_seconds := 0.65
@export var wake_strength := 0.055
@export var reach := 0.35

const PUFFS := 28
const WAKES := 16
var _clock := 0.0
var _forward := false
var _light: OmniLight3D
var _fire: ShaderMaterial
var _previous := {}
var _puffs: Array[MeshInstance3D] = []
var _wakes: Array[Node3D] = []
var _next := 0
var _stamp_time := 0.0
var _wick := Vector3(0, 0.173, 0)


func _ready() -> void:
    var room := get_node("../Room") as SimRoom
    var counter := room.prop_transform("counter")
    if counter.is_empty():
        set_process(false)
        return
    position = counter.transform * counter_offset
    _forward = RenderingServer.get_current_rendering_method() == "forward_plus"
    _build_candle()
    _build_smoke()
    if _forward:
        for i in WAKES:
            var wake := Node3D.new()
            add_child(wake)
            wake.hide()
            _fog(wake)
            _fog(wake)
            _wakes.append(wake)


func _mesh(shape: Mesh, at: Vector3, surface: Material) -> MeshInstance3D:
    var node := MeshInstance3D.new()
    node.mesh = shape
    node.position = at
    node.material_override = surface
    add_child(node)
    return node


func _cylinder(radius: float, height: float, base: float, surface: Material) -> void:
    var shape := CylinderMesh.new()
    shape.top_radius = radius
    shape.bottom_radius = radius
    shape.height = height
    _mesh(shape, Vector3.UP * (base + height * 0.5), surface)


func _build_candle() -> void:
    var brass := StandardMaterial3D.new()
    brass.albedo_color = Color("b88745")
    brass.metallic = 0.85
    brass.roughness = 0.27
    _cylinder(0.083, 0.009, 0.0, brass)
    var lip := TorusMesh.new()
    lip.outer_radius = 0.084
    lip.inner_radius = 0.074
    _mesh(lip, Vector3.UP * 0.01, brass)
    var wax := StandardMaterial3D.new()
    wax.albedo_color = Color("f4d9a6")
    wax.roughness = 0.55
    _cylinder(0.042, 0.149, 0.009, wax)
    var rim := TorusMesh.new()
    rim.outer_radius = 0.042
    rim.inner_radius = 0.029
    _mesh(rim, Vector3.UP * 0.157, wax)
    var wick := StandardMaterial3D.new()
    wick.albedo_color = Color("351f14")
    _cylinder(0.0018, 0.018, 0.158, wick)
    _fire = ShaderMaterial.new()
    _fire.shader = preload("res://look/candle.gdshader")
    var flame := QuadMesh.new()
    flame.size = Vector2(0.033, 0.056)
    var tip := _mesh(flame, _wick + Vector3.UP * 0.024, _fire)
    tip.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
    _light = OmniLight3D.new()
    _light.position = _wick + Vector3.UP * 0.04
    _light.light_color = Color("ffac58")
    _light.omni_range = 1.35
    _light.light_volumetric_fog_energy = 2.2
    _light.shadow_enabled = true
    add_child(_light)


func _fog(parent: Node3D) -> FogVolume:
    var volume := FogVolume.new()
    volume.shape = RenderingServer.FOG_VOLUME_SHAPE_ELLIPSOID
    var medium := FogMaterial.new()
    medium.edge_fade = 0.55
    medium.density = 0.0
    volume.material = medium
    parent.add_child(volume)
    return volume


func _build_smoke() -> void:
    # The soft core is narrower than a fog cell at room distance.
    var radial := GradientTexture2D.new()
    radial.fill = GradientTexture2D.FILL_RADIAL
    radial.fill_from = Vector2(0.5, 0.5)
    radial.fill_to = Vector2(1, 0.5)
    radial.gradient = Gradient.new()
    radial.gradient.colors = PackedColorArray([Color.WHITE, Color(1, 1, 1, 0)])
    var surface := StandardMaterial3D.new()
    surface.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
    surface.billboard_mode = BaseMaterial3D.BILLBOARD_ENABLED
    surface.billboard_keep_scale = true
    surface.albedo_texture = radial
    surface.albedo_color = Color(0.46, 0.50, 0.56, 0.23)
    var quad := QuadMesh.new()
    quad.size = Vector2.ONE
    for i in PUFFS:
        var puff := _mesh(quad, _wick, surface)
        puff.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
        puff.set_meta("age", smoke_seconds * i / PUFFS)
        puff.position += Vector3.UP * (0.06 + rise_speed * puff.get_meta("age"))
        if _forward:
            var volume := _fog(puff)
            volume.size = Vector3(1.2, 1.6, 1.2)
        _puffs.append(puff)


func _process(delta: float) -> void:
    _clock += delta
    var flicker := sin(12.3 * _clock) + 0.48 * sin(21.7 * _clock) + 0.22 * sin(37.0 * _clock)
    _light.light_energy = flame_energy * (1.0 + 0.09 * flicker)
    _fire.set_shader_parameter("bend", 0.13 * flicker)
    for puff in _puffs:
        var age: float = puff.get_meta("age") + delta
        if age >= smoke_seconds:
            age = fmod(age, smoke_seconds)
            puff.position = _wick + Vector3.UP * 0.06
        puff.set_meta("age", age)
        var t := age / smoke_seconds
        var phase := _clock * 3.0 - age * 5.0
        puff.position += Vector3(sin(phase) * 0.082, rise_speed, cos(phase * 0.7) * 0.044) * minf(delta, age)
        puff.scale = Vector3.ONE * lerpf(0.033, 0.18, t)
        var fade := smoothstep(0.0, 0.09, t) * (1.0 - smoothstep(0.18, 1.0, t))
        puff.transparency = 1.0 - fade
        if _forward:
            var volume := puff.get_child(0) as FogVolume
            volume.material.density = smoke_density * fade
    for wake in _wakes:
        if wake.visible:
            var life: float = wake.get_meta("life") - delta
            wake.set_meta("life", life)
            wake.visible = life > 0
            var strength: float = wake.get_meta("strength") * smoothstep(0, wake_seconds, life)
            wake.get_child(0).material.density = -strength
            wake.get_child(1).material.density = strength * 1.5
    _stamp_time += delta
    if _stamp_time >= 0.05:
        for body in get_node("../Room").get_children():
            if body.has_meta("air_half_size"):
                var point: Vector3 = body.global_position
                var start: Vector3 = _previous.get(body, point)
                _previous[body] = point
                disturb(start, point, body.get_meta("air_half_size"), _stamp_time)
        _stamp_time = 0.0


func disturb(start: Vector3, end: Vector3, half_size: Vector3, seconds: float) -> void:
    if seconds <= 0.0:
        return
    var motion := end - start
    var distance := motion.length()
    if distance < 0.002 or distance > 1.5 or half_size.length() < 0.075:
        return
    # Use the swept path so fast props still catch a narrow smoke column.
    var radius := maxf(half_size.x, half_size.z)
    for puff in _puffs:
        var nearest := Geometry3D.get_closest_point_to_segment(puff.global_position, start, end)
        var gap := (puff.global_position - nearest).abs() - Vector3(radius, half_size.y, radius)
        var weight := 1.0 - smoothstep(0.0, reach, gap.max(Vector3.ZERO).length())
        puff.global_position += motion * weight
    if not _forward:
        return
    # Leave a thinning pocket behind the body and gather haze at its leading face.
    var wake := _wakes[_next]
    _next = (_next + 1) % WAKES
    wake.global_position = start
    wake.set_meta("life", wake_seconds)
    var strength := wake_strength * minf(1.0, distance / seconds)
    wake.set_meta("strength", strength)
    wake.get_child(0).material.density = -strength
    wake.get_child(1).material.density = strength * 1.5
    var span := Vector3(radius, half_size.y, radius) * 2.0 + Vector3.ONE * reach
    wake.get_child(0).size = span
    wake.get_child(1).size = span * 0.8
    wake.get_child(1).position = motion + motion.normalized() * (radius + reach * 0.5)
    wake.show()
