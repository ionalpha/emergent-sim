extends Node3D

# One physics tick per input, two passes through the same pour for the movie.
const BOARD := preload("res://spill.gdshader")
const ROOM := "res://content/water_room/bundle.json"
const DOSE := 250000
const LENGTH := 420
const WIDTH := 32
const DEPTH := 12
var bench := SpillBench.new()
var tick := 0
var take := 0
var auto_play := false
var checking := false
var tilt := 0
var tray := false
var towel := false
var previous := PackedInt32Array()
var state := PackedInt32Array()
var field := Image.create(WIDTH, DEPTH, false, Image.FORMAT_RG8)
var texture := ImageTexture.create_from_image(field)
var board: ShaderMaterial
var print_mat: ShaderMaterial
var cup: Node3D
var cloth: Node3D
var stream: MeshInstance3D
var catcher: Node3D
var header: Label
var result: Label
var ledger: Label
var help: Label
var hashes: Array[String] = []

func _ready() -> void:
    var args := OS.get_cmdline_user_args()
    checking = args.has("--verify-spill")
    auto_play = checking or args.has("--show-spill")
    if not checking:
        stage()
    reset_board()
    if checking:
        for i in range(4 * LENGTH):
            if not simulate():
                get_tree().quit(1)
                return
        if hashes.size() != 4 or hashes[0] != hashes[2] or hashes[1] != hashes[3]:
            get_tree().quit(1)
            return
        print("spill replay passed ", hashes)
        get_tree().quit(0)

func reset_board() -> void:
    if not bench.open_room(FileAccess.get_file_as_bytes(ROOM)):
        push_error("Build the Godot extension and water room first")
        get_tree().quit(1)
    previous.clear()
    tick = 0
    tray = false
    tilt = 0
    towel = take % 2 == 1

func _unhandled_key_input(event: InputEvent) -> void:
    if auto_play or not event.is_pressed() or event.is_echo():
        return
    match event.keycode:
        KEY_T: towel = not towel
        KEY_C: tray = not tray
        KEY_R: reset_board()
        KEY_ESCAPE: get_tree().quit()

func _physics_process(_delta: float) -> void:
    if checking:
        return
    if not simulate():
        get_tree().quit(1)
        return
    draw_state()

func simulate() -> bool:
    if auto_play and tick == LENGTH:
        take += 1
        reset_board()
    if auto_play:
        tilt = clampi((tick - 42) * 18, 0, 1000)
        if tick > 200:
            tilt = maxi(0, 1000 - (tick - 200) * 18)
    else:
        tilt = clampi(tilt + (18 if Input.is_key_pressed(KEY_SPACE) else -18), 0, 1000)
    # Milligrams, milligrams per tick and equivalent head per cell.
    var controls := PackedInt32Array([tilt, int(tray), int(towel), DOSE, 2200, 700, 0, 320000, 1450, 12000])
    state = bench.advance(controls if controls != previous else PackedInt32Array())
    previous = controls
    if state.size() != 12 + WIDTH * DEPTH:
        return false
    var total := 0
    for i in range(6):
        total += state[i]
    if total != DOSE:
        push_error("Missing water at tick %d" % tick)
        return false
    tick += 1
    if auto_play and tick == LENGTH:
        print("spill take=", take, " mg=", state.slice(0,6), " hash=", bench.digest())
        hashes.append(bench.digest())
        if state[0] != 0 or (towel and (state[5] != 0 or state[11] == 0)) or (not towel and state[5] == 0):
            return false
        if not checking and take == 1:
            get_tree().quit()
    return true

func solid(tint: String, gloss := .6) -> StandardMaterial3D:
    var mat := StandardMaterial3D.new()
    mat.albedo_color = Color(tint)
    mat.roughness = gloss
    return mat

func surface(kind: int) -> ShaderMaterial:
    var mat := ShaderMaterial.new()
    mat.shader = BOARD
    mat.set_shader_parameter("surface", kind)
    mat.set_shader_parameter("water", texture)
    return mat

func mesh(parent: Node3D, shape: Mesh, pos: Vector3, mat: Material) -> MeshInstance3D:
    var part := MeshInstance3D.new()
    part.mesh = shape
    part.material_override = mat
    parent.add_child(part)
    part.position = pos
    return part

func block(parent: Node3D, pos: Vector3, size: Vector3, mat: Material) -> MeshInstance3D:
    var box := BoxMesh.new()
    box.size = size
    return mesh(parent, box, pos, mat)

func sheet(parent: Node3D, pos: Vector3, size: Vector2, mat: Material) -> void:
    var quad := PlaneMesh.new()
    quad.size = size
    mesh(parent, quad, pos, mat)

func tube(parent: Node3D, pos: Vector3, radius: float, height: float, mat: Material) -> MeshInstance3D:
    var cyl := CylinderMesh.new()
    cyl.height = height
    cyl.top_radius = radius
    cyl.bottom_radius = radius
    return mesh(parent, cyl, pos, mat)

func caption(canvas: CanvasLayer, top: float, size: int, color: String) -> Label:
    var label := Label.new()
    canvas.add_child(label)
    label.anchor_right = 1.0
    label.anchor_top = top
    label.anchor_bottom = top
    label.offset_left = 32.0
    label.offset_right = -32.0
    label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
    label.add_theme_font_size_override("font_size", size)
    label.add_theme_color_override("font_color", Color(color))
    label.add_theme_color_override("font_shadow_color", Color("091217"))
    label.add_theme_constant_override("shadow_offset_y", 2)
    return label

func stage() -> void:
    cup = Node3D.new()
    cloth = Node3D.new()
    catcher = Node3D.new()
    var window := get_window()
    window.content_scale_size = Vector2i(1280,720)
    window.content_scale_mode = Window.CONTENT_SCALE_MODE_CANVAS_ITEMS
    window.content_scale_aspect = Window.CONTENT_SCALE_ASPECT_KEEP
    var cam := Camera3D.new()
    add_child(cam)
    cam.projection = Camera3D.PROJECTION_ORTHOGONAL
    cam.size = 6.1
    cam.position = Vector3(0, 8, 5)
    cam.look_at(Vector3(0,.18,0))
    cam.current = true
    var env := Environment.new()
    env.background_mode = Environment.BG_COLOR
    env.background_color = Color("14232d")
    env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
    env.ambient_light_color = Color("d1e7fa")
    env.ambient_light_energy = .62
    env.tonemap_mode = Environment.TONE_MAPPER_FILMIC
    cam.environment = env
    var sun := DirectionalLight3D.new()
    add_child(sun)
    sun.rotation_degrees = Vector3(-52,-38,0)
    sun.light_energy = 1.65
    sun.light_color = Color("ffe2b9")
    sun.shadow_enabled = true
    sun.directional_shadow_max_distance = 20
    sun.light_angular_distance = 2.5
    block(self,Vector3(0,-.42,0),Vector3(30,.3,24),solid("1b3540"))
    block(self,Vector3(0,-.13,0),Vector3(8.28,.25,3.28),solid("71381e"))
    board = surface(0)
    sheet(self,Vector3.ZERO,Vector2(8,3),board)
    var trim := solid("bd8353")
    for side in [-1,1]:
        block(self,Vector3(0,.035,side*1.56),Vector3(8.26,.12,.12),trim)
        block(self,Vector3(side*4.06,.035,0),Vector3(.12,.12,3),trim)
    # Raised white border framing the printed landscape.
    print_mat = surface(2)
    block(self,Vector3(2.99,.017,0),Vector3(1.48,.034,2),solid("f1e7da"))
    sheet(self,Vector3(2.99,.038,0),Vector2(1.48,2),print_mat)
    add_child(cloth)
    cloth.position.x = .25
    block(cloth,Vector3(0,.05,0),Vector3(1.49,.1,3),solid("c8b694"))
    sheet(cloth,Vector3(0,.105,0),Vector2(1.5,3),surface(1))
    for side in [-1,1]:
        for i in range(42):
            block(cloth,Vector3(-.71+i*.034,.059,side*1.53),Vector3(.018,.022,.10+.03*sin(i)),trim)
    add_child(cup)
    cup.position = Vector3(-3.375,1.04,.125)
    var ceramic := solid("f4aa3b",.24)
    tube(cup,Vector3(-.38,-.41,0),.38,.81,ceramic)
    tube(cup,Vector3(-.38,0,0),.35,.012,solid("553524"))
    var handle := TorusMesh.new()
    handle.inner_radius = .134
    handle.outer_radius = .235
    mesh(cup,handle,Vector3(-.81,-.41,0),ceramic).rotation.z = PI/2
    stream = tube(self,Vector3(-3.375,.52,.125),.058,1.04,solid("45c7e6",.12))
    add_child(catcher)
    catcher.position = Vector3(-3.375,.16,.125)
    tube(catcher,Vector3.ZERO,.49,.27,solid("9eb6bc"))
    tube(catcher,Vector3(0,.14,0),.45,.02,solid("326683"))
    var canvas := CanvasLayer.new()
    add_child(canvas)
    header = caption(canvas,.045,19,"8bded8")
    result = caption(canvas,.10,34,"fff1d7")
    ledger = caption(canvas,.81,24,"faf5de")
    help = caption(canvas,.88,18,"9ed7d6")

func draw_state() -> void:
    cup.rotation.z = -1.98*tilt/1000.
    stream.visible = state[1] > 0
    stream.scale.x = sqrt(maxi(1,state[1])/2200.)
    stream.scale.z = stream.scale.x
    cloth.visible = towel
    catcher.visible = tray
    for z in range(DEPTH):
        for x in range(WIDTH):
            var depth := state[12+z*WIDTH+x]
            var wet := state[6+clampi(x-14,0,5)]
            field.set_pixel(x,z,Color(clampf(depth/1500.,0.,1.),clampf(wet/40000.,0.,1.),0.))
    texture.update(field)
    board.set_shader_parameter("seconds",tick/60.)
    print_mat.set_shader_parameter("stain",clampf(state[5]/12000.,0.,1.2))
    header.text = "REALITY SIM     /     THE 250 g SPILL"
    result.text = "The photograph got wet" if state[5] > 0 else ("The towel caught it" if state[4] > 0 else ("With a towel" if towel else "Without a towel"))
    ledger.text = "Cup + stream  %.1f g      Board  %.1f g      Towel  %.1f g      Photo  %.1f g" % [(state[0]+state[1])/1000., state[3]/1000., state[4]/1000., state[5]/1000.]
    if auto_play:
        help.text = "02   /   Same pour, dry towel" if towel else "01   /   Bare board"
    else:
        help.text = "Space   Pour      T   Towel      C   Catch tray (%.1f g)      R   Reset" % (state[2]/1000.)
