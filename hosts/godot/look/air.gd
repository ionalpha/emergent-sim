extends Node3D

const FanView = preload("res://look/fan.gd")
@export var counter_offset := Vector3(-0.41, 0.45, 0.14)
@export var flame_energy := 1.05
@export var flame_light_response := 8.0
@export var flame_light_travel := 0.016
@export var flame_light_flicker := 0.035
@export var smoke_seconds := 2.6
@export var rise_speed := 0.26
@export var smoke_density := 0.52
@export var wake_seconds := 0.65
@export_range(0.0, 1.0) var wake_strength := 0.5
@export_range(0.0, 0.5) var mist_density := 0.12
var _mist: FogVolume
var _pan: Node3D
@export var reach := 0.35

const PUFFS := 28
const WAKES := 16
const LEADING_GAIN := 1.5
var _density_per_wake := 0.0
var _clock := 0.0
var _forward := false
var _light: OmniLight3D
var _fire: ShaderMaterial
var _fan: FanView
var _room: SimRoom
var _puffs: Array[MeshInstance3D] = []
var _wakes: Array[Node3D] = []
var _next := 0
var _stamp_time := 0.0
var _wick := Vector3(0, 0.173, 0)


func _ready() -> void:
    var room := get_node("../Room") as SimRoom
    _room = room
    var fan := FanView.new()
    if fan.attach(room):
        _fan = fan
    var counter := room.prop_transform("counter")
    if counter.is_empty():
        set_process(false)
        return
    position = counter.transform * counter_offset
    _forward = RenderingServer.get_current_rendering_method() == "forward_plus"
    _build_candle()
    _build_smoke()
    if _forward:
        # Even a full pool overlapping in sunlight should only redistribute a
        # fraction of the room haze. Exclude steam added later by the pan.
        var environment := ($"../Environment" as WorldEnvironment).environment
        _density_per_wake = environment.volumetric_fog_density / (WAKES * LEADING_GAIN)
        _pan = room.prop_node("pan")
        if _pan:
            _mist = _fog(self)
            _mist.size = Vector3(0.48, 0.32, 0.48)
            _mist.visible = false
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
    _light.light_size = 0.009
    _light.shadow_normal_bias = 0.6
    _light.shadow_bias = 0.035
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
    surface.albedo_color = Color(0.32, 0.36, 0.42, 0.36)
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
    if _fan:
        _fan.update()
    _clock += delta
    var wind := _room.air_velocity(to_global(_wick))
    var lean := wind.limit_length(0.55) * 0.088
    _fire.set_shader_parameter("lean", lean)
    # The bright core stays near the wick as the tip bends. Smooth only the light centroid.
    var core := _wick + Vector3.UP * 0.04 + wind.limit_length(0.55) * flame_light_travel
    _light.position = _light.position.lerp(core, 1.0 - exp(-flame_light_response * delta))
    var flicker := sin(12.3 * _clock) + 0.48 * sin(21.7 * _clock) + 0.22 * sin(37.0 * _clock)
    _light.light_energy = flame_energy * (1.0 + flame_light_flicker * flicker)
    _fire.set_shader_parameter("bend", 0.13 * flicker)
    for puff in _puffs:
        var age: float = puff.get_meta("age") + delta
        if age >= smoke_seconds:
            age = fmod(age, smoke_seconds)
            puff.position = _wick + Vector3.UP * 0.052 + lean
        puff.set_meta("age", age)
        var t := age / smoke_seconds
        var phase := _clock * 3.0 - age * 5.0
        var drift := _room.air_velocity(puff.global_position)
        var curl := Vector3(sin(phase) * 0.082, rise_speed, cos(phase * 0.7) * 0.044)
        puff.position += (drift + curl) * minf(delta, age)
        puff.scale = Vector3.ONE * lerpf(0.033, 0.18, t)
        var fade := smoothstep(0.0, 0.045, t) * (1.0 - smoothstep(0.18, 1.0, t))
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
            wake.get_child(1).material.density = strength * LEADING_GAIN
    if not _forward:
        return
    if _mist:
        # The diffuse fringe above boiling water uses room humidity as a persistence proxy.
        var damp := smoothstep(0.45, 1.0, _room.measure("humidity_permille") * 0.001)
        var rate := maxf(0.0, _room.measure("evaporated_mg:pan"))
        var target := mist_density * damp * smoothstep(0.0, 5.0, rate)
        var medium := _mist.material as FogMaterial
        medium.density = lerpf(medium.density, target, 1.0 - exp(-delta * 2.0))
        if target > 0.0 and not _mist.visible:
            _mist.global_position = _pan.global_position + Vector3.UP * 0.34
        _mist.visible = medium.density > 0.0001
        if _mist.visible:
            var drift := _room.air_velocity(_mist.global_position).limit_length(0.6)
            var center := _pan.global_position + Vector3.UP * 0.34 + drift * 0.6
            _mist.global_position = _mist.global_position.lerp(center, 1.0 - exp(-delta * 3.0))
    _stamp_time += delta
    if _stamp_time >= 0.05:
        for index in WAKES:
            var source := _room.air_wake(index)
            if source.is_empty():
                break
            _stamp(source.start, source.motion, source.half_size)
        _stamp_time = 0.0



func _stamp(start: Vector3, motion: Vector3, half_size: Vector3) -> void:
    var radius := half_size.x
    # Leave a thinning pocket behind the body and gather haze at its leading face.
    var wake := _wakes[_next]
    _next = (_next + 1) % WAKES
    wake.global_position = start
    wake.set_meta("life", wake_seconds)
    var strength := _density_per_wake * wake_strength * minf(1.0, motion.length() * 60.0)
    wake.set_meta("strength", strength)
    wake.get_child(0).material.density = -strength
    wake.get_child(1).material.density = strength * LEADING_GAIN
    var span := Vector3(radius, half_size.y, radius) * 2.0 + Vector3.ONE * reach
    wake.get_child(0).size = span
    wake.get_child(1).size = span * 0.8
    wake.get_child(1).position = motion + motion.normalized() * (radius + reach * 0.5)
    wake.show()
