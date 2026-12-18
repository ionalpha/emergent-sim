extends MultiMeshInstance3D

@export_range(0, 100000) var budget := 4096
@onready var room: SimRoom = $"../Room"
var last_step := -1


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


func _process(_delta: float) -> void:
    if not room.world_ok() or last_step == room.step_count():
        return
    last_step = room.step_count()
    var data := room.dust_instances(budget)
    var count := data.size() / 12
    if multimesh.instance_count != count:
        multimesh.instance_count = count
    if count > 0:
        multimesh.buffer = data
