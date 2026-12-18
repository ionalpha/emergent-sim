extends MultiMeshInstance3D

@export_range(0, 100000) var budget := 4096
@onready var room: SimRoom = $"../Room"
var last_step := -1
@export_range(0.0, 0.1) var haze_density := 0.018
@export var bin_metres := Vector2(1.34, 1.5)
var haze: Array[FogVolume] = []
var sample_tick := -1


func _ready() -> void:
    var quad := QuadMesh.new()
    quad.size = Vector2(0.005, 0.005)
    var material := ShaderMaterial.new()
    material.shader = preload("res://look/dust.gdshader")
    quad.material = material
    cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
    multimesh = MultiMesh.new()
    multimesh.transform_format = MultiMesh.TRANSFORM_3D
    multimesh.mesh = quad
    if RenderingServer.get_current_rendering_method() == "forward_plus":
        for i in 6:
            var volume := FogVolume.new()
            volume.shape = RenderingServer.FOG_VOLUME_SHAPE_ELLIPSOID
            volume.size = Vector3(bin_metres.x, 1.1, bin_metres.y)
            var medium := FogMaterial.new()
            medium.edge_fade = 0.85
            medium.density = 0.0
            medium.albedo = Color("ffeed6")
            volume.material = medium
            add_child(volume)
            haze.append(volume)


func update_haze(data: PackedFloat32Array, count: int) -> void:
    # Sample at most 192 transforms, skipping settled grains. No particle readback from the GPU.
    var sums: Array[Vector3] = []
    sums.resize(6)
    var totals := PackedInt32Array([0, 0, 0, 0, 0, 0])
    var stride := maxi(1, ceili(count / 192.0))
    for i in range(0, count, stride):
        var base := i * 12
        if data[base + 6] != 0.0:
            continue
        var p := Vector3(data[base + 3], data[base + 7], data[base + 11])
        var bin := clampi(floori(p.x / bin_metres.x), 0, 2) + 3 * clampi(floori(p.z / bin_metres.y), 0, 1)
        sums[bin] += p
        totals[bin] += 1
    for i in 6:
        var volume := haze[i]
        var medium := volume.material as FogMaterial
        if totals[i] > 0:
            var center := sums[i] / totals[i]
            volume.position = center if medium.density == 0.0 else volume.position.lerp(center, 0.32)
        medium.density = lerpf(medium.density, haze_density * minf(totals[i] / 32.0, 1.0), 0.3)
        volume.visible = medium.density > 0.0001


func _process(_delta: float) -> void:
    if not room.world_ok() or last_step == room.step_count():
        return
    last_step = room.step_count()
    var data := room.dust_instances(budget)
    var count := data.size() / 12
    if not haze.is_empty() and (sample_tick < 0 or last_step - sample_tick >= 6):
        update_haze(data, count)
        sample_tick = last_step
    if multimesh.instance_count != count:
        multimesh.instance_count = count
    if count > 0:
        multimesh.buffer = data
