extends DirectionalLight3D

@export_range(0.0, 20.0) var sweep_degrees := 12.0
@export_range(10.0, 240.0) var cycle_minutes := 180.0
@onready var room: SimRoom = $"../Room"
@onready var start := basis

func _process(_dt: float) -> void:
    if room.world_ok():
        var phase := TAU * room.step_count() / (60.0 * 60.0 * cycle_minutes)
        basis = start.rotated(Vector3.UP, deg_to_rad(sweep_degrees) * sin(phase))
