extends Node3D

@export var counter_back_top := Vector3(0, 0.45, -0.296)
@export var backsplash_size := Vector2(1.2, 0.5)
@export var glass_pixels := Vector2i(280, 240)
@export var tile_pixels := Vector2i(144, 60)
@export var moving_hz := 60.0
@export var idle_hz := 15.0

const RECEIVERS := 1 << 19

class Surface:
    var center: Vector3
    var normal: Vector3
    var span: Vector2
    var material: ShaderMaterial
    var target: SubViewport
    var camera: Camera3D
    var eye: Vector3
    var age := INF

var surfaces: Array[Surface] = []
var cursor := 0

func _ready() -> void:
    if "--no-planar" in OS.get_cmdline_user_args():
        set_process(false)
        return
    if DisplayServer.get_name() == "headless" or RenderingServer.get_current_rendering_method() != "forward_plus":
        set_process(false)
        return
    if moving_hz <= 0 or idle_hz <= 0 or not is_finite(moving_hz + idle_hz):
        push_error("Reflection rates must be finite and positive")
        set_process(false)
        return
    var room := get_node("../Room") as SimRoom
    for pane: MeshInstance3D in get_tree().get_nodes_in_group("window_glass"):
        if room.is_ancestor_of(pane):
            var size := (pane.mesh as BoxMesh).size
            var glass := pane.material_override as StandardMaterial3D
            var coat := ShaderMaterial.new()
            coat.shader = preload("res://look/glass.gdshader")
            coat.set_shader_parameter("span", Vector2(size.z, size.y))
            if register_surface(pane, Vector3.LEFT, Vector2(size.z, size.y), glass_pixels, coat):
                glass.next_pass = coat
    var counter := room.prop_transform("counter")
    if counter.is_empty():
        return
    if not backsplash_size.is_finite() or backsplash_size.x <= 0 or backsplash_size.y <= 0 or not counter_back_top.is_finite():
        push_error("Invalid backsplash_size or counter_back_top")
        return
    var panel := MeshInstance3D.new()
    var quad := QuadMesh.new()
    quad.size = backsplash_size
    panel.mesh = quad
    panel.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
    add_child(panel)
    panel.global_transform = counter.transform * Transform3D(Basis.IDENTITY,
        counter_back_top + Vector3.UP * backsplash_size.y * 0.5)
    var glaze := ShaderMaterial.new()
    glaze.shader = preload("res://look/tile.gdshader")
    panel.material_override = glaze
    register_surface(panel, panel.global_basis.z, backsplash_size, tile_pixels, glaze)

func register_surface(mesh: MeshInstance3D, normal: Vector3, span: Vector2,
        pixels: Vector2i, material: ShaderMaterial) -> bool:
    if pixels.x < 2 or pixels.y < 2 or pixels.x > 512 or pixels.y > 512:
        push_error("Reflection target dimensions must be 2 to 512 pixels")
        return false
    var s := Surface.new()
    s.center = mesh.global_position
    s.normal = normal.normalized()
    s.span = span
    s.material = material
    mesh.layers = RECEIVERS
    s.target = SubViewport.new()
    # Match the near rectangle even if an opening is resized.
    var height := mini(pixels.y, roundi(pixels.x * span.y / span.x))
    s.target.size = Vector2i(roundi(height * span.x / span.y), height)
    s.target.render_target_update_mode = SubViewport.UPDATE_DISABLED
    s.target.gui_disable_input = true
    s.target.positional_shadow_atlas_size = 0
    add_child(s.target)
    s.camera = Camera3D.new()
    s.camera.cull_mask &= ~RECEIVERS
    # Keep the main view's expensive GI, fog and post effects out of both captures.
    var env := Environment.new()
    env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
    s.camera.environment = env
    s.target.add_child(s.camera)
    material.set_shader_parameter("reflection", s.target.get_texture())
    surfaces.append(s)
    return true

static func visible(s: Surface, planes: Array[Plane]) -> bool:
    var right := s.normal.cross(Vector3.UP)
    for p in planes:
        var extent := absf(p.normal.dot(right)) * s.span.x + absf(p.normal.y) * s.span.y
        if p.distance_to(s.center) > extent * 0.5:
            return false
    return true

static func aim(s: Surface, eye: Vector3, distance: float, far_plane: float) -> void:
    # The whole receiver is the near rectangle. Off-axis views slide the frustum
    # along the wall, so every texel stays attached to the same point on it.
    var mirrored := eye - 2.0 * distance * s.normal
    var axes := Basis.looking_at(s.normal, Vector3.UP)
    var offset := axes.inverse() * (s.center - mirrored)
    s.camera.global_transform = Transform3D(axes, mirrored)
    s.camera.set_frustum(s.span.y, Vector2(offset.x, offset.y), distance, distance + far_plane)
    s.eye = eye
    s.age = 0
    s.target.render_target_update_mode = SubViewport.UPDATE_ONCE

func _process(delta: float) -> void:
    var viewer := get_viewport().get_camera_3d()
    if viewer == null or surfaces.is_empty():
        return
    var eye := viewer.global_position
    var planes := viewer.get_frustum()
    var used := false
    var start := cursor
    for i in surfaces.size():
        var index := (start + i) % surfaces.size()
        var s := surfaces[index]
        s.age += delta
        var distance := (eye - s.center).dot(s.normal)
        if distance <= viewer.near or not visible(s, planes):
            if not is_inf(s.age):
                s.material.set_shader_parameter("active_capture", false)
                s.age = INF
            continue
        var hz := idle_hz if eye.is_equal_approx(s.eye) else moving_hz
        if used or s.age * hz < 1.0:
            continue
        if is_inf(s.age):
            s.material.set_shader_parameter("active_capture", true)
        aim(s, eye, distance, viewer.far)
        cursor = (index + 1) % surfaces.size()
        used = true
