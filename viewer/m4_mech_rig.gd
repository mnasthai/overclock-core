extends Node3D
## Modular Blender mechs with painted cel values, screen-limited ink, and seat-specific armor markings.

const Replay := preload("res://m1_replay.gd")
const Timeline := preload("res://m4_timeline.gd")
const CEL := preload("res://mech_cel.gdshader")
const INK := preload("res://mech_ink.gdshader")
const GUARD := preload("res://mech_guard.gdshader")
const CONTACT := preload("res://mech_contact.gdshader")
const PILOT_BADGE := preload("res://m4_pilot_badge.gd")
const PILOTS := preload("res://m4_pilot_liveries.gd")
const PILOT_ARMOR := preload("res://m4_pilot_armor.gd")

const SEAT_COLORS := [
	Color("#00DCFF"),  # P0 Electric Cyber Cyan
	Color("#FF6422"),  # P1 Solar Blaze Orange
	Color("#B95EFF"),  # P2 Neon Violet
	Color("#24F27C"),  # P3 Acid Volt Green
]

static func seat_color(idx: int) -> Color:
	return SEAT_COLORS[idx % SEAT_COLORS.size()]

const CHAR_SCALE := 1.38
const SEAT_HALF := [Color("#179cb1"), Color("#d95832"), Color("#8f55cc"), Color("#23aa70")]
const SEAT_SHADOW := [Color("#245675"), Color("#81394d"), Color("#56407d"), Color("#216568")]
const CERAMIC := Color("#f5efdb")
const OUTLINE_INK := Color("#17172d")
const GOLD_ACCENT := Color("#ffc765")
const ALERT_RED := Color("#ff4856")

const MODEL_DIR := "res://assets/models/"

var seat: int = 0
var team_color: Color = SEAT_COLORS[0]
var livery_id: String = ""
var kit: Replay.Loadout

# Rig hierarchy nodes
var ground_group: Node3D
var shadow_disc: MeshInstance3D
var team_ring: MeshInstance3D
var aim_tick: MeshInstance3D
var pivot: Node3D
var torso_group: Node3D
var head_node: Node3D
var eye_anchor: Marker3D
var arm_l_pivot: Node3D
var arm_r_pivot: Node3D
var leg_l_pivot: Node3D
var leg_r_pivot: Node3D
var quad_chassis: Node3D
var shoulder_pod: Node3D
var melee_holder: Node3D
var melee_piston: Node3D
var booster_flames: Array[Node3D] = []
var guard_dome: MeshInstance3D
var stagger_beacon: Node3D
var stagger_aura_mat: StandardMaterial3D
var stagger_shell: MeshInstance3D
var stagger_shell_mat: StandardMaterial3D
var stagger_arc_a: MeshInstance3D
var stagger_arc_b: MeshInstance3D
var stagger_ring_outer: MeshInstance3D
var stagger_ring_inner: MeshInstance3D
var stagger_halo: Node3D
var slow_ring: MeshInstance3D
var cast_ring: MeshInstance3D

# Expressive visor eyes
var eyes_normal: Node3D
var eyes_intense: Node3D
var eyes_stagger: Node3D
var eyes_happy: Node3D

# Dynamic materials for hit-flash & weapon glow
var _flash_mats: Array[ShaderMaterial] = []
var _last_signals := Vector3.ZERO
var _mat_map: Dictionary = {}
var _booster_prints: Dictionary = {}
var _mat_glow: StandardMaterial3D
var _glow_color: Color
var _visor_mat: ShaderMaterial
var _guard_mat: ShaderMaterial
var _contact_mat: ShaderMaterial
var _ring_mat: StandardMaterial3D
var _pod_base_pos: Vector3 = Vector3.ZERO
var _piston_base_z: float = 0.0
var _melee_id: String = "PULSE_BLADE"
var _is_heavy: bool = false
var _roster_paint: Dictionary


func build(seat_idx: int, loadout: Replay.Loadout, pilot_id: String = "") -> void:
	seat = seat_idx
	kit = loadout
	team_color = seat_color(seat)
	livery_id = pilot_id.strip_edges().to_lower()
	_melee_id = kit.melee_id if kit != null else "PULSE_BLADE"
	var frame_id := kit.frame_id if kit != null else "STD_FRAME"
	var booster_id := kit.booster_id if kit != null else "STD_BOOSTER"
	_is_heavy = frame_id == "HEAVY_FRAME"
	_roster_paint = PILOTS.paint_for(livery_id)

	_build_paints()
	var mat_base: ShaderMaterial = _mat_map["ArmorBase"]
	var mat_accent: ShaderMaterial = _mat_map["ArmorAccent"]
	var mat_dark: ShaderMaterial = _mat_map["DarkFrame"]
	var mat_eye := _make_emit_mat(_glow_color.lightened(0.54), 0.55)
	var mat_eye_alert := _make_emit_mat(ALERT_RED.lightened(0.28), 0.55)
	var mat_eye_happy := _make_emit_mat(Color("#fff2a8"), 0.55)

	# 1) Ground contact shadow + luminous tactical identity ring + aim arrow
	ground_group = Node3D.new()
	add_child(ground_group)

	var shadow_mesh := PlaneMesh.new()
	var shadow_radius := 1.10 if _is_heavy else 0.68
	shadow_mesh.size = Vector2.ONE * shadow_radius * 2.0
	shadow_disc = MeshInstance3D.new()
	shadow_disc.mesh = shadow_mesh
	shadow_disc.position = Vector3(0.0, 0.008, 0.0)
	shadow_disc.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_contact_mat = ShaderMaterial.new()
	_contact_mat.shader = CONTACT
	_contact_mat.set_shader_parameter("radius", shadow_radius)
	_contact_mat.set_shader_parameter("quadruped", _is_heavy)
	shadow_disc.material_override = _contact_mat
	ground_group.add_child(shadow_disc)

	var team_radius := 0.80 if _is_heavy else 0.70
	_ring_mat = _make_emit_mat(team_color, 0.24)
	if livery_id.is_empty():
		team_ring = MeshInstance3D.new()
		team_ring.mesh = _ring_arcs(team_radius - 0.055, team_radius, 4, 14.0)
		team_ring.position.y = 0.025
		team_ring.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		team_ring.material_override = _ring_mat
	else:
		team_ring = PILOT_BADGE.make(livery_id, team_radius)
	ground_group.add_child(team_ring)

	var tick_mesh := PrismMesh.new()
	tick_mesh.size = Vector3(0.30, 0.34, 0.03)
	aim_tick = MeshInstance3D.new()
	aim_tick.mesh = tick_mesh
	aim_tick.position = Vector3(0.0, 0.030, -0.92 if _is_heavy else -0.82)
	aim_tick.rotation_degrees = Vector3(-90.0, 0.0, 0.0)
	aim_tick.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	aim_tick.material_override = _ring_mat
	ground_group.add_child(aim_tick)

	# 2) Main figurine pivot (foot center at local origin, faces -Z, +X is right)
	pivot = Node3D.new()
	add_child(pivot)

	var frame_tag := "light" if frame_id == "LIGHT_FRAME" else ("heavy" if _is_heavy else "std")
	var hip_x := 0.16 if frame_tag == "light" else (0.24 if _is_heavy else 0.18)

	# Legs (HEAVY gets the unmistakable 4-leg tetrapod quad chassis!)
	leg_l_pivot = Node3D.new()
	leg_l_pivot.position = Vector3(-hip_x, 0.40, 0.0)
	pivot.add_child(leg_l_pivot)
	leg_r_pivot = Node3D.new()
	leg_r_pivot.position = Vector3(hip_x, 0.40, 0.0)
	pivot.add_child(leg_r_pivot)

	if _is_heavy:
		quad_chassis = _spawn_glb("quad_chassis_heavy.glb")
		pivot.add_child(quad_chassis)
	else:
		leg_l_pivot.add_child(_spawn_glb("leg_%s.glb" % frame_tag))
		leg_r_pivot.add_child(_spawn_glb("leg_%s.glb" % frame_tag))
		_build_greave(leg_l_pivot, frame_tag, mat_base, mat_dark)
		_build_greave(leg_r_pivot, frame_tag, mat_base, mat_dark)

	# Torso group (rotates independently for wide melee cleaves!)
	torso_group = Node3D.new()
	torso_group.position = Vector3(0.0, 0.40, 0.0)
	pivot.add_child(torso_group)
	torso_group.add_child(_spawn_glb("torso_%s.glb" % frame_tag))
	_build_sternum(frame_tag, mat_base, mat_accent, mat_dark)
	if livery_id == "astra":
		_build_astra_skirt(frame_tag, mat_base, mat_accent, _mat_map["PilotTrim"])

	# Helmet and all four expression layers share this neck transform.
	head_node = Node3D.new()
	head_node.name = "HeadCore"
	head_node.position = Vector3(0.0, 0.56 if _is_heavy else 0.52, 0.0)
	torso_group.add_child(head_node)
	var eye_z := -0.310
	var eye_y := 0.220
	if livery_id.is_empty():
		head_node.add_child(_spawn_glb("head_%s.glb" % frame_tag))
		eye_z = -0.315 if _is_heavy else (-0.295 if frame_tag == "light" else -0.282)
		eye_y = 0.205 if _is_heavy else (0.215 if frame_tag == "light" else 0.232)
		_build_helmet_trim(frame_tag, eye_y, eye_z, mat_base, mat_accent, mat_dark)
	else:
		head_node.scale = Vector3.ONE * (1.08 if _is_heavy else 1.0)
		head_node.add_child(_spawn_glb("head_%s.glb" % livery_id))
	_build_eyes(head_node, eye_y, eye_z, mat_eye, mat_eye_alert, mat_eye_happy)
	eye_anchor = Marker3D.new()
	eye_anchor.position = Vector3(0.0, eye_y, eye_z - 0.02)
	head_node.add_child(eye_anchor)

	# Arms + Shoulder Armor + Right-Hand Blender Melee Weapon + Left-Shoulder Blender Weapon Pod!
	var sh_x := 0.50 if _is_heavy else (0.29 if frame_tag == "light" else 0.34)
	var sh_y := 0.44 if _is_heavy else 0.40

	arm_l_pivot = Node3D.new()
	arm_l_pivot.position = Vector3(-sh_x, sh_y, 0.0)
	torso_group.add_child(arm_l_pivot)
	_build_arm_limb(arm_l_pivot, -1.0, frame_tag, mat_base, mat_accent, mat_dark)

	arm_r_pivot = Node3D.new()
	arm_r_pivot.position = Vector3(sh_x, sh_y, 0.0)
	torso_group.add_child(arm_r_pivot)
	_build_arm_limb(arm_r_pivot, 1.0, frame_tag, mat_base, mat_accent, mat_dark)
	_build_melee_mount(arm_r_pivot)

	# Left-shoulder Fire-Control Pod (matches RAIL / MISSILE / BAZOOKA / PULSE!)
	shoulder_pod = Node3D.new()
	_pod_base_pos = Vector3(-sh_x - 0.02, sh_y + 0.22, -0.02)
	shoulder_pod.position = _pod_base_pos
	torso_group.add_child(shoulder_pod)
	var pod_glb := "pod_pulse.glb"
	if kit != null:
		if kit.slots.has("RAIL_BEAM"):
			pod_glb = "pod_rail.glb"
		elif kit.slots.has("MISSILE"):
			pod_glb = "pod_missile.glb"
		elif kit.slots.has("BAZOOKA"):
			pod_glb = "pod_bazooka.glb"
	shoulder_pod.add_child(_spawn_glb(pod_glb))

	# Back Booster Pack (Blender GLB: Standard / Swept Delta Wings / Twin Giant Rocket Silos!)
	_build_booster_mount(torso_group, booster_id)

	# Body-attached combat signals follow the same replay pose as the armor.
	_build_status_fx()


func _build_paints() -> void:
	var base: ShaderMaterial
	var accent: ShaderMaterial
	var trim: ShaderMaterial
	match livery_id:
		"astra":
			base = _make_mech_mat(Color("#f4f6ef"), Color("#c5d8d0"), Color("#82969c"), Color("#fffaf1"), 0.50, 1.35)
			accent = _make_mech_mat(Color("#21765f"), Color("#155343"), Color("#173c41"), Color("#8cd2b1"), 0.57, 1.35)
			trim = _make_mech_mat(Color("#acd7c4"), Color("#79b79e"), Color("#487c71"), Color("#e2faeb"), 0.50, 0.82)
			_glow_color = Color("#70e3bd")
		"sol":
			base = _make_mech_mat(Color("#fff9e8"), Color("#dadfc5"), Color("#a1b39c"), Color("#fffdf3"), 0.35, 1.38)
			accent = _make_mech_mat(Color("#75ca78"), Color("#4c9c63"), Color("#35694f"), Color("#bee8a7"), 0.44, 1.35)
			trim = _make_mech_mat(Color("#b2e58a"), Color("#8ac97f"), Color("#508763"), Color("#ecfbd0"), 0.36, 0.82)
			_glow_color = Color("#a7ed66")
		"fable":
			base = _make_mech_mat(Color("#ffead5"), Color("#d9c1b3"), Color("#a38b91"), Color("#fff8e9"), 0.39, 1.38)
			accent = _make_mech_mat(Color("#852f4d"), Color("#64233f"), Color("#3d2037"), Color("#c47276"), 0.46, 1.32)
			trim = _make_mech_mat(Color("#bd6249"), Color("#94432f"), Color("#65323b"), Color("#eaa37e"), 0.52, 0.88)
			_mat_map["DarkFrame"] = _make_mech_mat(Color("#493748"), Color("#352b39"), Color("#292334"), Color("#89778a"), 0.31, 0.92)
			_mat_map["HazardGold"] = _make_mech_mat(Color("#e9bd73"), Color("#ba8a53"), Color("#816150"), Color("#fff0c5"), 0.61, 0.76)
			_visor_mat = _make_mech_mat(Color("#3f303c"), Color("#302530"), Color("#211d2b"), Color("#916860"), 0.52, 0.86)
			_glow_color = Color("#ffad49")
		"opus":
			base = _make_mech_mat(Color("#fff1da"), Color("#e4cfb6"), Color("#a99d9c"), Color("#fffaec"), 0.40, 1.38)
			accent = _make_mech_mat(Color("#ef8241"), Color("#c5582f"), Color("#8d3e36"), Color("#ffc38b"), 0.50, 1.32)
			trim = _make_mech_mat(Color("#68463d"), Color("#513833"), Color("#3a2a32"), Color("#ac8170"), 0.45, 0.92)
			_mat_map["DarkFrame"] = _make_mech_mat(Color("#513b40"), Color("#3d3038"), Color("#292532"), Color("#9b8186"), 0.30, 0.92)
			_mat_map["HazardGold"] = _make_mech_mat(Color("#edbb62"), Color("#c28f48"), Color("#8a654d"), Color("#fff0b5"), 0.63, 0.76)
			_visor_mat = _make_mech_mat(Color("#3e3439"), Color("#302a34"), Color("#23202c"), Color("#997760"), 0.51, 0.86)
			_glow_color = Color("#ffbc54")
		_:
			if _roster_paint.is_empty():
				livery_id = ""
				base = _make_mech_mat(CERAMIC, Color("#a4a9c2"), Color("#606585"), Color("#faf5e6"), 0.34, 1.5)
				accent = _make_mech_mat(team_color, SEAT_HALF[seat], SEAT_SHADOW[seat], team_color.lightened(0.68), 0.52, 1.4)
				_glow_color = team_color
			else:
				base = _pilot_lacquer(_roster_paint["base"], 0.42, 1.32)
				accent = _pilot_lacquer(_roster_paint["accent"], 0.50, 1.24)
				trim = _pilot_lacquer(_roster_paint["trim"], 0.49, 0.85)
				_mat_map["DarkFrame"] = _pilot_lacquer(_roster_paint["dark"], 0.30, 0.90)
				_mat_map["HazardGold"] = _pilot_lacquer(_roster_paint["metal"], 0.65, 0.72)
				_visor_mat = _pilot_lacquer(_roster_paint["visor"], 0.54, 0.86)
				_glow_color = Color(_roster_paint["glow"])

	if livery_id.is_empty():
		_mat_map["DarkFrame"] = _make_mech_mat(Color("#4e5874"), Color("#33364f"), Color("#1e2137"), Color("#8094ac"), 0.28, 1.0)
		_mat_map["HazardGold"] = _make_mech_mat(GOLD_ACCENT, Color("#d18955"), Color("#86506b"), Color("#fff0b6"), 0.58, 0.9)
		_visor_mat = _make_mech_mat(Color("#363d60"), Color("#232b49"), Color("#161b33"), Color("#799bbc"), 0.62, 1.1)
	elif livery_id == "astra" or livery_id == "sol":
		_mat_map["DarkFrame"] = _make_mech_mat(Color("#495b5b"), Color("#344646"), Color("#243335"), Color("#9aafa6"), 0.28, 1.0)
		_mat_map["HazardGold"] = _make_mech_mat(Color("#e7c48a"), Color("#bc995f"), Color("#896d56"), Color("#fff1c8"), 0.57, 0.9)
		_visor_mat = _make_mech_mat(Color("#284342"), Color("#1c3234"), Color("#15252c"), Color("#6eac9e"), 0.56, 0.9)
	if not livery_id.is_empty():
		_mat_map["PilotTrim"] = trim
		_mat_map["VisorGlass"] = _visor_mat
	_mat_glow = _make_emit_mat(_glow_color.lightened(0.25), 0.38)
	_mat_map["ArmorBase"] = base
	_mat_map["ArmorAccent"] = accent
	_mat_map["GlowCore"] = _mat_glow
	_mat_map["BrightSteel"] = _make_mech_mat(Color("#cadde5"), Color("#8394af"), Color("#424b70"), Color("#f6fffd"), 0.82, 0.8)


func _pilot_lacquer(hex_color: String, lacquer: float, outline: float) -> ShaderMaterial:
	var paint := Color(hex_color)
	var mid := paint * Color(0.81, 0.81, 0.85)
	var shade := paint.lerp(Color("#191930"), 0.53)
	var rim := paint.lerp(Color("#fff6e9"), 0.53)
	return _make_mech_mat(paint, mid, shade, rim, lacquer, outline)


func _spawn_glb(filename: String) -> Node3D:
	var path := MODEL_DIR + filename
	var res := ResourceLoader.load(path)
	if res is PackedScene:
		var inst := (res as PackedScene).instantiate() as Node3D
		if inst != null:
			_apply_materials_recursive(inst)
			return inst
	push_warning("Fallback: could not load GLB " + path)
	return Node3D.new()


func _apply_materials_recursive(node: Node) -> void:
	if node is MeshInstance3D:
		var mi := node as MeshInstance3D
		var mesh := mi.mesh
		if mesh != null:
			for s in range(mesh.get_surface_count()):
				var smat := mesh.surface_get_material(s)
				if livery_id.is_empty() and str(mi.name).begins_with("visor"):
					mi.set_surface_override_material(s, _visor_mat)
				elif smat != null and _mat_map.has(smat.resource_name):
					mi.set_surface_override_material(s, _mat_map[smat.resource_name])
				elif smat != null:
					# Match prefix if Blender appended .001
					for k_var in _mat_map.keys():
						var k: String = str(k_var)
						if smat.resource_name.begins_with(k):
							mi.set_surface_override_material(s, _mat_map[k])
							break
	for child in node.get_children():
		_apply_materials_recursive(child)


func _build_arm_limb(parent: Node3D, side: float, frame_tag: String, mat_b: Material, mat_a: Material, mat_d: Material) -> void:
	var sh_sz := Vector3(0.22, 0.22, 0.28) if frame_tag == "heavy" else (Vector3(0.14, 0.14, 0.20) if frame_tag == "light" else Vector3(0.18, 0.18, 0.22))
	var shoulder_joint: Material = _mat_map["PilotTrim"] if livery_id == "opus" else mat_a
	var sh := _part_box(sh_sz, shoulder_joint)
	sh.position = Vector3(side * 0.04, 0.03, 0.0)
	parent.add_child(sh)

	# A stepped, swept armor plate gives the two shoulders a readable print silhouette.
	var shell := Node3D.new()
	shell.position = Vector3(side * (0.17 if _is_heavy else 0.11), 0.22 if _is_heavy else 0.12, -0.015)
	shell.rotation.z = -side * (0.18 if frame_tag == "light" else 0.10)
	parent.add_child(shell)
	var shell_width := 0.34 if _is_heavy else (0.20 if frame_tag == "light" else 0.27)
	var shell_length := 0.48 if _is_heavy else (0.43 if frame_tag == "light" else 0.36)
	var contour := PackedVector2Array([
		Vector2(-0.46, -0.31), Vector2(0.21, -0.55), Vector2(0.56, -0.30),
		Vector2(0.51, 0.17), Vector2(0.22, 0.54), Vector2(-0.45, 0.30)])
	match livery_id:
		"sol":
			contour = PackedVector2Array([
				Vector2(-0.52,-0.31), Vector2(-0.30,-0.52), Vector2(0.32,-0.54), Vector2(0.64,-0.31),
				Vector2(0.64,0.22), Vector2(0.36,0.51), Vector2(-0.32,0.49), Vector2(-0.52,0.25)])
		"fable":
			contour = PackedVector2Array([
				Vector2(-0.48,-0.23), Vector2(0.07,-0.52), Vector2(0.61,-0.36), Vector2(0.78,0.03),
				Vector2(0.62,0.38), Vector2(0.21,0.64), Vector2(-0.42,0.38)])
		"opus":
			contour = PackedVector2Array([
				Vector2(-0.47,-0.39), Vector2(0.29,-0.46), Vector2(0.65,-0.22),
				Vector2(0.55,0.30), Vector2(0.24,0.42), Vector2(-0.47,0.25)])
	for i in range(contour.size()):
		contour[i] *= Vector2(side * shell_width, shell_length)
	if side < 0.0:
		contour.reverse()
	var shoulder_paint := mat_b if side > 0.0 else mat_a
	match livery_id:
		"astra":
			shoulder_paint = mat_b
		"sol", "fable":
			shoulder_paint = mat_a
		"opus":
			shoulder_paint = _mat_map["PilotTrim"]
		"gemini_carbon", "gemini_hydrogen", "grok", "glm", "qwen", "mimo", "doubao":
			shoulder_paint = mat_b
		"deepseek", "kimi":
			shoulder_paint = mat_a
	var pauldron := _shell_plate(contour, 0.041, 0.060, shoulder_paint)
	shell.add_child(pauldron)
	if livery_id == "sol":
		# Two enamel sleeve stripes occupy the aft edge, clear of the seat stencil.
		for row in range(2):
			var stripe := _part_box(Vector3(shell_width * 0.60, 0.005, 0.014), mat_b, false)
			stripe.position = Vector3(side * shell_width * 0.07, 0.043, shell_length * (0.23 + 0.09 * row))
			shell.add_child(stripe)
	if side > 0.0:
		var stencil := Color("#ffe6b9") if livery_id in ["fable", "opus"] else OUTLINE_INK
		if not _roster_paint.is_empty():
			var color: Color = (shoulder_paint as ShaderMaterial).get_shader_parameter("lit_paint")
			if color.get_luminance() < 0.36:
				stencil = Color("#fff4e5")
		shell.add_child(_painted_seat_number(0.044, stencil))

	var r := 0.062 if frame_tag == "light" else (0.092 if frame_tag == "heavy" else 0.075)
	var upper := _part_capsule(r * (1.24 if livery_id == "sol" else 1.0), 0.28, mat_a if livery_id == "sol" else mat_b)
	upper.position = Vector3(side * 0.04, -0.15, -0.02)
	parent.add_child(upper)
	if livery_id == "sol":
		var cuff := _round_plate(r * 1.19, 0.028, mat_b)
		cuff.position = Vector3(side * 0.04, -0.228, -0.02)
		parent.add_child(cuff)

	var fist := _part_box(Vector3(r * 2.1, r * 1.9, r * 2.2), mat_d)
	fist.position = Vector3(side * 0.04, -0.30, -0.05)
	parent.add_child(fist)


func _build_helmet_trim(frame_tag: String, ey: float, ez: float, bone: Material, lacquer: Material, joint: Material) -> void:
	# The asymmetrical ivory stripe is also legible from the overhead broadcast camera.
	var flash_shape := PackedVector2Array([
		Vector2(0.062, -0.155), Vector2(0.125, -0.155), Vector2(0.177, 0.13),
		Vector2(0.144, 0.151), Vector2(0.116, 0.045), Vector2(0.099, 0.066)])
	var flash := _shell_plate(flash_shape, 0.005, 0.005, bone)
	flash.position.y = 0.425 if _is_heavy else (0.434 if frame_tag == "light" else 0.459)
	if frame_tag == "light":
		flash.rotation.x = deg_to_rad(-8.0)
	head_node.add_child(flash)
	var temple_width := 0.29 if _is_heavy else (0.23 if frame_tag == "light" else 0.25)
	for side in [-1.0, 1.0]:
		var cheek := PackedVector2Array([Vector2(-0.044, -0.16), Vector2(0.047, -0.096),
			Vector2(0.067, 0.029), Vector2(0.021, 0.095), Vector2(-0.051, 0.058)])
		if side < 0.0:
			for j in range(cheek.size()):
				cheek[j].x = -cheek[j].x
			cheek.reverse()
		var jaw := _shell_plate(cheek, 0.035, 0.056, bone)
		jaw.position = Vector3(side * (0.245 if _is_heavy else 0.194), ey - 0.050, ez + 0.112)
		jaw.rotation.z = side * -0.28
		head_node.add_child(jaw)
		# Split brow and vented cheek guards taper around the expressive optics.
		var brow := _front_panel(head_node, [Vector2(0.018,0.025), Vector2(0.68,0.060),
			Vector2(1.0,0.145), Vector2(0.74,0.162), Vector2(0.22,0.117), Vector2(0.012,0.079)],
			side * temple_width, ey, ez - 0.018, 0.017, bone)
		var brow_stripe := _part_box(Vector3(temple_width * 0.41, 0.008, 0.018), lacquer, false)
		brow_stripe.position = Vector3(side * temple_width * 0.51, 0.0185, 0.103)
		brow_stripe.rotation.y = -side * 0.32
		brow.add_child(brow_stripe)
		var cheek_guard := _front_panel(head_node, [Vector2(0.40,-0.168), Vector2(0.83,-0.118),
			Vector2(1.01,-0.034), Vector2(0.95,0.029), Vector2(0.70,0.010), Vector2(0.58,-0.076)],
			side * temple_width, ey, ez - 0.017, 0.023, bone)
		for row in range(2):
			var gill := _part_box(Vector3(0.052, 0.005, 0.010), joint, false)
			gill.position = Vector3(side * temple_width * 0.77, 0.024, -0.043 - row * 0.021)
			gill.rotation.y = -side * 0.42
			cheek_guard.add_child(gill)
	var chin := _front_panel(head_node, [Vector2(-0.088,0.022),Vector2(-0.053,-0.048),
		Vector2(0.0,-0.086),Vector2(0.056,-0.047),Vector2(0.088,0.022),Vector2(0.0,0.005)],
		1.0, ey - 0.065, ez - 0.022, 0.028, lacquer)
	chin.rotation.x += 0.10


func _build_sternum(frame_tag: String, bone: Material, lacquer: Material, joint: Material) -> void:
	var width := 0.365 if _is_heavy else (0.235 if frame_tag == "light" else 0.275)
	var front := -0.415 if _is_heavy else (-0.304 if frame_tag == "light" else -0.327)
	var y := 0.335
	var has_pilot_armor := not _roster_paint.is_empty()
	var backplate := _front_panel(torso_group, [Vector2(-0.99,0.104),Vector2(-0.69,-0.088), Vector2(0.0,-0.153),
		Vector2(0.69,-0.088),Vector2(0.99,0.104),Vector2(0.77,0.153),Vector2(-0.77,0.153)],
		width, y, front + 0.025, 0.014, joint)
	backplate.name = "SternumBacking"
	backplate.rotation.y = 0.0
	for side in [-1.0, 1.0]:
		var chest_paint := bone if side < 0.0 else lacquer
		if livery_id in ["astra", "fable", "opus"]:
			chest_paint = bone
		elif livery_id == "sol":
			chest_paint = lacquer
		elif has_pilot_armor:
			chest_paint = joint if livery_id in ["gemini_carbon", "grok", "glm", "doubao"] else bone
		var plate := _front_panel(torso_group, [Vector2(0.085,-0.058),Vector2(0.27,-0.107),
			Vector2(0.82,-0.028),Vector2(1.04,0.102),Vector2(0.78,0.155),Vector2(0.28,0.111),Vector2(0.086,0.050)],
			side * width, y, front - 0.012, 0.024, chest_paint)
		if has_pilot_armor:
			continue
		if side < 0.0:
			var marking := _painted_seat_number(0.0)
			plate.name = "NumberPlate"
			marking.name = "SeatStencil"
			marking.position = Vector3(side * width * 0.54, 0.026, 0.049)
			marking.scale = Vector3.ONE * 0.78
			marking.rotation.y = PI
			plate.add_child(marking)
		else:
			for row in range(2):
				var cut := _part_box(Vector3(width * 0.51, 0.006, 0.016), joint, false)
				cut.position = Vector3(side * width * 0.59, 0.025, 0.068 - row * 0.035)
				cut.rotation.y = -side * 0.30
				plate.add_child(cut)
	if has_pilot_armor:
		PILOT_ARMOR.new().build(self, width, y, front)
		return
	var socket := _front_panel(torso_group, [Vector2(-0.085,0.030),Vector2(-0.066,-0.035),
		Vector2(0.0,-0.068),Vector2(0.069,-0.035),Vector2(0.086,0.030),Vector2(0.0,0.048)],
		1.0, y - 0.015, front - 0.035, 0.018, joint)
	var core := _part_box(Vector3(0.092, 0.008, 0.018), _mat_glow, false)
	core.position = Vector3(0.0, 0.020, 0.0)
	socket.add_child(core)
	match livery_id:
		"sol":
			_build_sol_collar(width, y, front, bone, lacquer)
		"fable":
			_build_fable_mantle(width, y, front)
		"opus":
			_build_opus_coat(width, y, front)


func _build_astra_skirt(frame_tag: String, pearl: Material, jade: Material, mint: Material) -> void:
	# Three overlapping leaves fan backward, outward, and forward at each hip.
	var width := 0.24 if _is_heavy else (0.155 if frame_tag == "light" else 0.18)
	var leaf_shape := PackedVector2Array([Vector2(-0.059,-0.025), Vector2(0.046,-0.035),
		Vector2(0.087,0.081), Vector2(0.075,0.176), Vector2(0.016,0.264),
		Vector2(-0.040,0.319), Vector2(-0.070,0.183), Vector2(-0.083,0.084)])
	var fillet := PackedVector2Array([Vector2(0.037,0.036), Vector2(0.055,0.086),
		Vector2(0.039,0.162), Vector2(-0.027,0.273), Vector2(0.018,0.159)])
	for side: float in [-1.0, 1.0]:
		for index in range(3):
			var leaf := _shell_plate(leaf_shape, 0.014, 0.014, jade if index == 0 else pearl)
			leaf.name = "SkirtLeaf_%s_%d" % ["L" if side < 0.0 else "R", index]
			leaf.position = Vector3(side * width, 0.146 + 0.015 * index, 0.091 - 0.074 * index)
			leaf.rotation = Vector3(deg_to_rad(57.0 - 7.0 * index), side * deg_to_rad(37.0 + 44.0 * index), 0.0)
			leaf.scale = Vector3(1.24 if _is_heavy else 1.0, 1.0, 1.39 - 0.14 * index)
			torso_group.add_child(leaf)
			var inlay := _shell_plate(fillet, 0.0015, 0.001, mint if index == 0 else jade)
			inlay.position.y = 0.015
			inlay.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			leaf.add_child(inlay)


func _build_sol_collar(width: float, y: float, front: float, cream: Material, grass: Material) -> void:
	# Each jacket panel flares toward the waist; the paired cream lapels meet at a round clasp.
	for side: float in [-1.0, 1.0]:
		var hem := _front_panel(torso_group, [Vector2(0.27,0.003), Vector2(0.64,0.031),
			Vector2(0.86,-0.019), Vector2(0.97,-0.174), Vector2(0.81,-0.215), Vector2(0.30,-0.174)],
			side * width, y, front + 0.048, 0.013, grass)
		hem.rotation.x += 0.15
		_front_panel(torso_group, [Vector2(0.04,0.054), Vector2(0.25,0.140), Vector2(0.74,0.175),
			Vector2(0.98,0.114), Vector2(0.73,0.083), Vector2(0.37,0.095), Vector2(0.10,0.024)],
			side * width, y, front - 0.047, 0.014, cream)
	var clasp := _round_plate(0.053, 0.019, cream)
	clasp.name = "CollarClasp"
	clasp.position = Vector3(0.0, y + 0.029, front - 0.073)
	clasp.rotation.x = -PI * 0.5
	torso_group.add_child(clasp)
	var center := _round_plate(0.028, 0.008, _mat_map["PilotTrim"])
	center.position.y = 0.012
	clasp.add_child(center)


func _build_fable_mantle(width: float, y: float, front: float) -> void:
	var wine: Material = _mat_map["ArmorAccent"]
	var gold: Material = _mat_map["HazardGold"]
	# The mantle opens down the front. Its two long panels clear the spine-mounted booster.
	var mantle_shape := PackedVector2Array([Vector2(-0.061,-0.026), Vector2(0.074,-0.026),
		Vector2(0.118,0.186), Vector2(0.158,0.440), Vector2(0.142,0.570),
		Vector2(0.031,0.662), Vector2(-0.098,0.607), Vector2(-0.150,0.443), Vector2(-0.089,0.133)])
	var hem_shape := PackedVector2Array([Vector2(-0.143,0.440), Vector2(-0.090,0.584),
		Vector2(0.029,0.633), Vector2(0.137,0.552), Vector2(0.139,0.570),
		Vector2(0.030,0.652), Vector2(-0.100,0.600)])
	for side: float in [-1.0, 1.0]:
		var cape := _shell_plate(mantle_shape, 0.021, 0.020, wine)
		cape.name = "MantleLeft" if side < 0.0 else "MantleRight"
		cape.position = Vector3(side * width * 1.11, 0.480, 0.051)
		cape.rotation = Vector3(deg_to_rad(59.0), side * deg_to_rad(46.0), side * 0.042)
		cape.scale.x = width / 0.26
		torso_group.add_child(cape)
		var hem := _shell_plate(hem_shape, 0.002, 0.001, gold)
		hem.position.y = 0.022
		hem.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		cape.add_child(hem)
		_front_panel(torso_group, [Vector2(0.030,0.056), Vector2(0.27,0.143), Vector2(0.87,0.192),
			Vector2(1.29,0.143), Vector2(1.32,0.068), Vector2(0.76,0.092), Vector2(0.10,0.020)],
			side * width, y, front - 0.040, 0.016, wine)
		_front_panel(torso_group, [Vector2(0.084,0.028), Vector2(0.76,0.097),
			Vector2(1.26,0.079), Vector2(1.25,0.089), Vector2(0.76,0.110), Vector2(0.11,0.040)],
			side * width, y, front - 0.058, 0.002, gold)
	var clasp := _round_plate(0.044, 0.016, gold)
	clasp.position = Vector3(0, y + 0.043, front - 0.073)
	clasp.rotation.x = -PI * 0.5
	torso_group.add_child(clasp)
	var jewel := _round_plate(0.025, 0.006, _mat_glow)
	jewel.position.y = 0.010
	clasp.add_child(jewel)

	var lantern := Node3D.new()
	lantern.name = "BeltLantern"
	lantern.position = Vector3(width * 0.77, 0.06, front + 0.054)
	torso_group.add_child(lantern)
	var hanger := _part_box(Vector3(0.015, 0.082, 0.018), gold)
	hanger.position.y = 0.075
	lantern.add_child(hanger)
	lantern.add_child(_part_capsule(0.041, 0.107, _mat_glow, false))
	for rim_y: float in [-0.048, 0.044]:
		var rim := _round_plate(0.049, 0.016, gold)
		rim.position.y = rim_y
		lantern.add_child(rim)
	for angle in range(4):
		var bar := _part_box(Vector3(0.011, 0.083, 0.011), gold)
		var phi := TAU * angle / 4.0 + PI * 0.25
		bar.position = Vector3(0.040 * sin(phi), 0.0, 0.040 * cos(phi))
		lantern.add_child(bar)


func _build_opus_coat(width: float, y: float, front: float) -> void:
	var orange: Material = _mat_map["ArmorAccent"]
	var mocha: Material = _mat_map["PilotTrim"]
	var gold: Material = _mat_map["HazardGold"]
	var navy := _make_mech_mat(Color("#43465e"), Color("#33364e"), Color("#27283c"), Color("#868b9e"), 0.31, 0.78)
	# Short mocha cape, followed by six separate orange pleats with the navy hem of the reference skirt.
	var pleat_shape := PackedVector2Array([Vector2(-0.061,0.0), Vector2(0.059,-0.009),
		Vector2(0.093,0.162), Vector2(0.112,0.302), Vector2(-0.103,0.315), Vector2(-0.090,0.168)])
	var band_shape := PackedVector2Array([Vector2(-0.099,0.258), Vector2(0.102,0.249),
		Vector2(0.109,0.297), Vector2(-0.100,0.309)])
	for side: float in [-1.0, 1.0]:
		_front_panel(torso_group, [Vector2(0.062,0.087), Vector2(0.20,0.171), Vector2(0.80,0.180),
			Vector2(1.21,0.120), Vector2(1.20,0.075), Vector2(0.70,0.120), Vector2(0.115,0.051)],
			side * width, y, front - 0.043, 0.018, mocha)
		_front_panel(torso_group, [Vector2(0.055,0.092), Vector2(0.170,0.094), Vector2(0.324,-0.025),
			Vector2(0.179,-0.053), Vector2(0.10,0.015)], side * width, y, front - 0.057,
			0.011, orange if side > 0.0 else navy)
		for fold in range(3):
			var angle := deg_to_rad(153.0 - 60.0 * fold)
			var waist_direction := Vector3(side * sin(angle), 0.0, cos(angle))
			var panel := _shell_plate(pleat_shape, 0.014, 0.012, orange)
			panel.name = "SkirtPleat_%s_%d" % ["L" if side < 0.0 else "R", fold]
			panel.position = Vector3(waist_direction.x * width * 0.78, 0.150, waist_direction.z * absf(front) * 0.63)
			panel.rotation = Vector3(deg_to_rad(63.0), side * angle, 0.0)
			panel.scale.x = width / 0.24
			torso_group.add_child(panel)
			var hem := _shell_plate(band_shape, 0.002, 0.001, navy)
			hem.position.y = 0.016
			hem.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			panel.add_child(hem)
			var binding := _part_box(Vector3(0.177, 0.003, 0.008), gold, false)
			binding.position = Vector3(0.0, 0.020, 0.270)
			binding.rotation.y = 0.050
			panel.add_child(binding)
	var watch := _round_plate(0.051, 0.014, gold)
	watch.name = "WaistChronometer"
	watch.position = Vector3(-width * 0.74, 0.034, front - 0.013)
	watch.rotation.x = -PI * 0.5
	torso_group.add_child(watch)
	var dial := _round_plate(0.038, 0.007, _mat_map["ArmorBase"])
	dial.position.y = 0.009
	watch.add_child(dial)
	for tilt: float in [-0.83, 0.43]:
		var hand := _part_box(Vector3(0.007, 0.003, 0.027), mocha, false)
		hand.position = Vector3(0.010 * sin(tilt), 0.014, 0.010 * cos(tilt))
		hand.rotation.y = tilt
		watch.add_child(hand)


func _round_plate(radius: float, thickness: float, paint: Material) -> MeshInstance3D:
	var disc := CylinderMesh.new()
	disc.top_radius = radius
	disc.bottom_radius = radius
	disc.height = thickness
	disc.radial_segments = 16
	disc.rings = 0
	var part := MeshInstance3D.new()
	part.mesh = disc
	part.material_override = paint
	return part


func _front_panel(parent: Node3D, points: PackedVector2Array, x_scale: float, y: float,
		z: float, relief: float, paint: Material) -> MeshInstance3D:
	var contour := points.duplicate()
	for i in range(contour.size()):
		contour[i].x *= x_scale
	var panel := _shell_plate(contour, relief, 0.014, paint)
	panel.position = Vector3(0.0, y, z)
	panel.rotation = Vector3(-PI * 0.5, -signf(x_scale) * 0.12 if absf(x_scale) < 0.5 else 0.0, 0.0)
	parent.add_child(panel)
	return panel


func _build_greave(leg: Node3D, frame_tag: String, bone: Material, joint: Material) -> void:
	var width := 0.88 if frame_tag == "light" else 1.04
	var sole := _shell_plate([Vector2(-0.088,-0.169), Vector2(-0.029,-0.241),
		Vector2(0.053,-0.228), Vector2(0.096,-0.131), Vector2(0.093,0.077), Vector2(-0.084,0.089)],
		0.023, 0.019, joint)
	sole.scale.x = width
	sole.position.y = -0.379
	leg.add_child(sole)
	var toe := _shell_plate([Vector2(-0.081,-0.145),Vector2(-0.014,-0.226),Vector2(0.067,-0.190),
		Vector2(0.085,-0.098),Vector2(0.021,-0.069),Vector2(-0.073,-0.092)], 0.031, 0.012, bone)
	toe.scale.x = width
	toe.position = Vector3(0.0, -0.344, -0.009)
	leg.add_child(toe)


func _face(surface: SurfaceTool, a: Vector3, b: Vector3, c: Vector3) -> void:
	var n := (c - a).cross(b - a).normalized()
	for point in [a, b, c]:
		surface.set_normal(n)
		surface.add_vertex(point)


# Contours are counterclockwise in X/Z. The inset upper edge makes a bevel that catches the cel key.
func _shell_plate(contour: PackedVector2Array, rise: float, depth: float, paint: Material) -> MeshInstance3D:
	var center := Vector2.ZERO
	var area := 0.0
	for i in range(contour.size()):
		center += contour[i]
		area += contour[i].cross(contour[(i + 1) % contour.size()])
	if area < 0.0:
		contour = contour.duplicate()
		contour.reverse()
	center /= contour.size()
	var top := Vector3(center.x, rise, center.y)
	var base := Vector3(center.x, -depth, center.y)
	var surface := SurfaceTool.new()
	surface.begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in range(contour.size()):
		var p := contour[i]
		var q := contour[(i + 1) % contour.size()]
		var e := Vector3(p.x, 0.0, p.y)
		var f := Vector3(q.x, 0.0, q.y)
		var e_cap := e.lerp(Vector3(center.x, 0.0, center.y), 0.16) + Vector3.UP * rise
		var f_cap := f.lerp(Vector3(center.x, 0.0, center.y), 0.16) + Vector3.UP * rise
		var e_base := e + Vector3.DOWN * depth
		var f_base := f + Vector3.DOWN * depth
		_face(surface, top, e_cap, f_cap)
		_face(surface, e_cap, e, f)
		_face(surface, e_cap, f, f_cap)
		_face(surface, e, e_base, f_base)
		_face(surface, e, f_base, f)
		_face(surface, base, f_base, e_base)
	var plate := MeshInstance3D.new()
	plate.mesh = surface.commit()
	plate.material_override = paint
	return plate


# Stencil the actual seat (0–3) onto the right shoulder without a camera-facing label or a font atlas.
func _painted_seat_number(height := 0.044, pigment := OUTLINE_INK) -> MeshInstance3D:
	var strokes := [Vector4(-0.042,-0.066,0.042,-0.066),Vector4(0.046,-0.060,0.046,-0.008),
		Vector4(0.046,0.006,0.046,0.058), Vector4(-0.042,0.064,0.042,0.064),
		Vector4(-0.046,0.006,-0.046,0.058), Vector4(-0.046,-0.060,-0.046,-0.008),
		Vector4(-0.042,-0.001,0.042,-0.001)]
	var mask: int = [0x3f, 0x06, 0x5b, 0x4f][seat]
	var surface := SurfaceTool.new()
	surface.begin(Mesh.PRIMITIVE_TRIANGLES)
	for i in range(strokes.size()):
		if (mask & (1 << i)) == 0:
			continue
		var stroke: Vector4 = strokes[i]
		var a := Vector2(stroke.x, stroke.y)
		var b := Vector2(stroke.z, stroke.w)
		var normal := (b - a).orthogonal().normalized() * 0.009
		var corners := [a - normal, a + normal, b + normal, b - normal]
		var vertices := PackedVector3Array()
		for corner: Vector2 in corners:
			vertices.append(Vector3(corner.x - corner.y * 0.13, height, corner.y))
		_face(surface, vertices[0], vertices[1], vertices[2])
		_face(surface, vertices[0], vertices[2], vertices[3])
	var number := MeshInstance3D.new()
	number.mesh = surface.commit()
	number.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	number.material_override = _make_emit_mat(pigment, 0.0)
	return number


func _ring_arcs(inner: float, outer: float, segments: int, gap_deg: float) -> Mesh:
	var surface := SurfaceTool.new()
	surface.begin(Mesh.PRIMITIVE_TRIANGLES)
	var sector := TAU / segments
	var extent := sector - deg_to_rad(gap_deg)
	var slices := ceili(24.0 / segments)
	for k in range(segments):
		for i in range(slices):
			var angle := sector * k + deg_to_rad(gap_deg) * 0.5 + extent * i / slices
			var next_angle := angle + extent / slices
			var a := Vector3(sin(angle), 0.0, -cos(angle))
			var b := Vector3(sin(next_angle), 0.0, -cos(next_angle))
			_face(surface, a * inner, a * outer, b * outer)
			_face(surface, a * inner, b * outer, b * inner)
	return surface.commit()


func _build_melee_mount(parent: Node3D) -> void:
	melee_holder = Node3D.new()
	melee_holder.position = Vector3(0.06, -0.29, -0.08)
	parent.add_child(melee_holder)

	if _melee_id == "PILE_BUNKER":
		melee_holder.add_child(_spawn_glb("melee_pile_bunker.glb"))
		melee_piston = Node3D.new()
		_piston_base_z = -0.36
		melee_piston.position = Vector3(0.0, 0.0, _piston_base_z)
		melee_piston.add_child(_spawn_glb("pile_spike.glb"))
		melee_holder.add_child(melee_piston)
	elif _melee_id == "LASER_WHIP":
		melee_holder.add_child(_spawn_glb("melee_laser_whip.glb"))
	else:
		melee_holder.add_child(_spawn_glb("melee_pulse_blade.glb"))


func _build_booster_mount(parent: Node3D, booster_id: String) -> void:
	var pack := Node3D.new()
	pack.position = Vector3(0.0, 0.32, 0.24 if _is_heavy else 0.20)
	parent.add_child(pack)

	var b_tag := "quick" if booster_id == "QUICK_BOOSTER" else ("assault" if booster_id == "ASSAULT_BOOSTER" else "std")
	var housing := _spawn_glb("booster_%s.glb" % b_tag)
	pack.add_child(housing)
	for part in housing.find_children("*", "MeshInstance3D", true, false):
		var panel := part as MeshInstance3D
		var part_name := str(panel.name)
		var axis := Vector3.ZERO
		if part_name.begins_with("wing_hi_"):
			axis = Vector3(-1.0 if part_name.contains("-") else 1.0, 0.0, 0.48)
		elif part_name.begins_with("silo_"):
			axis = Vector3.UP
		if axis == Vector3.ZERO:
			continue
		if not _booster_prints.has(axis):
			var paint: ShaderMaterial = _mat_map["ArmorAccent"].duplicate()
			paint.set_shader_parameter("print_axis", axis)
			_booster_prints[axis] = paint
			_flash_mats.append(paint)
		panel.set_surface_override_material(0, _booster_prints[axis])

	var flame_col := team_color
	if booster_id == "QUICK_BOOSTER":
		flame_col = Color("#51dafd")
	elif booster_id == "ASSAULT_BOOSTER":
		flame_col = Color("#ff985b")
	var flame_material := _make_emit_mat(flame_col, 0.42)
	flame_material.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	flame_material.albedo_color.a = 0.67
	var inner_mat := _make_emit_mat(Color("#fff7db"), 0.45)

	var noz_offsets: Array[Vector3] = []
	var noz_rad := 0.11
	if booster_id == "QUICK_BOOSTER":
		noz_offsets = [Vector3(-0.26, -0.02, 0.28), Vector3(0.26, -0.02, 0.28)]
		noz_rad = 0.10
	elif booster_id == "ASSAULT_BOOSTER":
		noz_offsets = [Vector3(-0.27, -0.34, 0.50), Vector3(0.27, -0.34, 0.50)]
		noz_rad = 0.16
	else:
		noz_offsets = [Vector3(-0.16, -0.10, 0.34), Vector3(0.16, -0.10, 0.34)]
		noz_rad = 0.11

	for pos in noz_offsets:
		var f_root := Node3D.new()
		f_root.position = pos
		# The jets extend along local -Y. Tilt them toward the open exhaust ports at the back (+Z).
		f_root.rotation_degrees = Vector3(-52.0 if booster_id == "ASSAULT_BOOSTER" else -72.0, 0.0, 0.0)
		pack.add_child(f_root)

		var outer_c := CylinderMesh.new()
		outer_c.top_radius = noz_rad
		outer_c.bottom_radius = 0.006
		outer_c.height = 0.85
		outer_c.radial_segments = 6
		var outer_mi := MeshInstance3D.new()
		outer_mi.mesh = outer_c
		outer_mi.position = Vector3(0.0, -0.42, 0.0)
		outer_mi.material_override = flame_material
		outer_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		f_root.add_child(outer_mi)

		var inner_c := CylinderMesh.new()
		inner_c.top_radius = noz_rad * 0.64
		inner_c.bottom_radius = 0.004
		inner_c.height = 0.52
		inner_c.radial_segments = 8
		var inner_mi := MeshInstance3D.new()
		inner_mi.mesh = inner_c
		inner_mi.position = Vector3(0.0, -0.26, 0.0)
		inner_mi.material_override = inner_mat
		inner_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		f_root.add_child(inner_mi)

		booster_flames.append(f_root)


func _build_eyes(parent: Node3D, ey: float, ez: float, mat_n: Material, mat_a: Material, mat_h: Material) -> void:
	eyes_normal = Node3D.new()
	eyes_intense = Node3D.new()
	eyes_stagger = Node3D.new()
	eyes_happy = Node3D.new()
	parent.add_child(eyes_normal)
	parent.add_child(eyes_intense)
	parent.add_child(eyes_stagger)
	parent.add_child(eyes_happy)

	# The sisters share an amber eye on the viewer's left and a rose eye on the right.
	var amber := mat_n
	var rose := mat_n
	if livery_id == "gemini_carbon" or livery_id == "gemini_hydrogen":
		amber = _make_emit_mat(Color("#ffcd72"), 0.55)
		rose = _make_emit_mat(Color("#ff9ad3"), 0.55)
	for sx in [-1.0, 1.0]:
		var steady_eye := amber if sx > 0.0 else rose
		var e_n := _part_box(Vector3(0.105, 0.042, 0.022), steady_eye, false)
		e_n.position = Vector3(sx * 0.096, ey, ez - 0.008)
		e_n.rotation.z = sx * 0.13
		eyes_normal.add_child(e_n)

		var e_i := _part_box(Vector3(0.115, 0.031, 0.022), steady_eye, false)
		e_i.position = Vector3(sx * 0.098, ey, ez - 0.008)
		e_i.rotation_degrees = Vector3(0.0, 0.0, sx * 18.0)
		eyes_intense.add_child(e_i)

		for rot_z in [42.0, -42.0]:
			var bar := _part_box(Vector3(0.102, 0.024, 0.022), mat_a, false)
			bar.position = Vector3(sx * 0.098, ey, ez)
			bar.rotation_degrees = Vector3(0.0, 0.0, rot_z)
			eyes_stagger.add_child(bar)

		for side_k in [-1.0, 1.0]:
			var leg := _part_box(Vector3(0.062, 0.024, 0.022), mat_h, false)
			leg.position = Vector3(sx * 0.098 + side_k * 0.018, ey + 0.012, ez)
			leg.rotation_degrees = Vector3(0.0, 0.0, side_k * -34.0)
			eyes_happy.add_child(leg)

	eyes_intense.visible = false
	eyes_stagger.visible = false
	eyes_happy.visible = false


func _build_status_fx() -> void:
	# 1) Honeycomb drawn only on the forward arc of the shell.
	var dome_mesh := SphereMesh.new()
	dome_mesh.radius = 0.96
	dome_mesh.height = 1.55
	dome_mesh.radial_segments = 36
	dome_mesh.rings = 16
	guard_dome = MeshInstance3D.new()
	guard_dome.mesh = dome_mesh
	guard_dome.position = Vector3(0.0, 0.72, -0.14)
	guard_dome.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	_guard_mat = ShaderMaterial.new()
	_guard_mat.shader = GUARD
	guard_dome.material_override = _guard_mat
	guard_dome.visible = false
	pivot.add_child(guard_dome)

	# 2) Overload arcs and a low-opacity wash preserve the underlying team paint.
	stagger_beacon = Node3D.new()
	stagger_beacon.visible = false
	ground_group.add_child(stagger_beacon)

	# Layer A: Soft pulsing crimson-orange floor aura disc radiating around the mech's feet
	var aura_disc := CylinderMesh.new()
	aura_disc.top_radius = 1.42
	aura_disc.bottom_radius = 1.42
	aura_disc.height = 0.014
	aura_disc.radial_segments = 28
	var aura_mi := MeshInstance3D.new()
	aura_mi.mesh = aura_disc
	aura_mi.position = Vector3(0.0, 0.018, 0.0)
	aura_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	stagger_aura_mat = StandardMaterial3D.new()
	stagger_aura_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	stagger_aura_mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	stagger_aura_mat.albedo_color = Color(1.0, 0.16, 0.12, 0.24)
	stagger_aura_mat.emission_enabled = true
	stagger_aura_mat.emission = ALERT_RED
	stagger_aura_mat.emission_energy_multiplier = 2.2
	aura_mi.material_override = stagger_aura_mat
	stagger_beacon.add_child(aura_mi)

	# Broken outer arcs leave the floor markings visible under a pair of staggered units.
	stagger_ring_outer = MeshInstance3D.new()
	stagger_ring_outer.mesh = _ring_arcs(1.21, 1.31, 6, 14.0)
	stagger_ring_outer.position = Vector3(0.0, 0.05, 0.0)
	stagger_ring_outer.scale = Vector3(1.0, 0.25, 1.0)
	stagger_ring_outer.material_override = _make_emit_mat(ALERT_RED, 0.60)
	stagger_ring_outer.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	stagger_beacon.add_child(stagger_ring_outer)

	var inner_tor := TorusMesh.new()
	inner_tor.inner_radius = 0.86
	inner_tor.outer_radius = 0.96
	inner_tor.rings = 6
	stagger_ring_inner = MeshInstance3D.new()
	stagger_ring_inner.mesh = inner_tor
	stagger_ring_inner.position = Vector3(0.0, 0.09, 0.0)
	stagger_ring_inner.scale = Vector3(1.0, 0.30, 1.0)
	stagger_ring_inner.material_override = _make_emit_mat(GOLD_ACCENT, 0.54)
	stagger_ring_inner.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	stagger_beacon.add_child(stagger_ring_inner)

	# Layer C: Soft body-hugging crimson overload shell + twin tilted short-circuit arc rings!
	var sh_sphere := SphereMesh.new()
	sh_sphere.radius = 0.96
	sh_sphere.height = 1.56
	sh_sphere.radial_segments = 16
	sh_sphere.rings = 8
	stagger_shell = MeshInstance3D.new()
	stagger_shell.mesh = sh_sphere
	stagger_shell.position = Vector3(0.0, 0.88, 0.0)
	stagger_shell.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	stagger_shell_mat = StandardMaterial3D.new()
	stagger_shell_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	stagger_shell_mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	stagger_shell_mat.cull_mode = BaseMaterial3D.CULL_FRONT  # Soft inner-rim glow around silhouette!
	stagger_shell_mat.albedo_color = Color(1.0, 0.20, 0.14, 0.28)
	stagger_shell_mat.emission_enabled = true
	stagger_shell_mat.emission = ALERT_RED
	stagger_shell_mat.emission_energy_multiplier = 2.6
	stagger_shell.material_override = stagger_shell_mat
	stagger_beacon.add_child(stagger_shell)

	var arc_tor := TorusMesh.new()
	arc_tor.inner_radius = 0.94
	arc_tor.outer_radius = 1.00
	arc_tor.rings = 20
	arc_tor.ring_segments = 6
	var arc_mat_r := _make_emit_mat(ALERT_RED.lightened(0.12), 0.50)
	var arc_mat_g := _make_emit_mat(GOLD_ACCENT, 0.45)

	stagger_arc_a = MeshInstance3D.new()
	stagger_arc_a.mesh = arc_tor
	stagger_arc_a.position = Vector3(0.0, 0.82, 0.0)
	stagger_arc_a.rotation_degrees = Vector3(36.0, 0.0, 22.0)
	stagger_arc_a.material_override = arc_mat_r
	stagger_arc_a.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	stagger_beacon.add_child(stagger_arc_a)

	stagger_arc_b = MeshInstance3D.new()
	stagger_arc_b.mesh = arc_tor
	stagger_arc_b.position = Vector3(0.0, 0.82, 0.0)
	stagger_arc_b.rotation_degrees = Vector3(-38.0, 45.0, -24.0)
	stagger_arc_b.scale = Vector3(0.88, 0.88, 0.88)
	stagger_arc_b.material_override = arc_mat_g
	stagger_arc_b.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	stagger_beacon.add_child(stagger_arc_b)

	# Overhead subtle overload spark diamonds
	stagger_halo = Node3D.new()
	stagger_halo.position = Vector3(0.0, 1.52, 0.0)
	stagger_halo.visible = false
	pivot.add_child(stagger_halo)
	var star_mat := _make_emit_mat(GOLD_ACCENT, 0.55)
	for i in range(4):
		var ang := float(i) * TAU / 4.0
		var s := _part_box(Vector3(0.11, 0.11, 0.11), star_mat, false)
		s.position = Vector3(cos(ang) * 0.44, 0.0, sin(ang) * 0.44)
		s.rotation_degrees = Vector3(45.0, 45.0, 0.0)
		stagger_halo.add_child(s)

	# 3) EMP Slow ring
	var sl_torus := TorusMesh.new()
	sl_torus.inner_radius = 0.62
	sl_torus.outer_radius = 0.70
	slow_ring = MeshInstance3D.new()
	slow_ring.mesh = sl_torus
	slow_ring.position = Vector3(0.0, 0.50, 0.0)
	slow_ring.material_override = _make_emit_mat(Color("#72EBFF"), 2.4)
	slow_ring.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	slow_ring.visible = false
	pivot.add_child(slow_ring)

	# 4) CAST_LOCK targeting charge ring
	var cl_torus := TorusMesh.new()
	cl_torus.inner_radius = 0.80
	cl_torus.outer_radius = 0.94
	cast_ring = MeshInstance3D.new()
	cast_ring.mesh = cl_torus
	cast_ring.position = Vector3(0.0, 0.10, 0.0)
	cast_ring.material_override = _make_emit_mat(ALERT_RED, 2.8)
	cast_ring.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	cast_ring.visible = false
	ground_group.add_child(cast_ring)


func apply_pose(pose: Timeline.UnitPose, frame_idx: int) -> void:
	visible = pose.visible
	if not pose.visible:
		return

	position = pose.pos
	rotation.y = pose.yaw

	ground_group.visible = not pose.falling and pose.ko_t < 0.8
	ground_group.position.y = -pose.pos.y
	var grounded_hop := pose.hop
	if pose.pos.y <= 0.02 and not pose.booster_burst and not pose.falling:
		grounded_hop *= 0.14 if pose.expression == 3 else 0.42
	var lift := clampf((maxf(pose.pos.y, 0.0) + grounded_hop) / 3.0, 0.0, 1.0)
	shadow_disc.scale = Vector3.ONE * (1.0 + 0.20 * lift)
	_contact_mat.set_shader_parameter("lift", lift)
	pivot.position.y = grounded_hop * CHAR_SCALE
	pivot.scale = pose.scale_vec * CHAR_SCALE
	pivot.rotation = Vector3(-pose.lean, 0.0, pose.roll)

	torso_group.rotation.y = pose.twist
	head_node.rotation = Vector3(-pose.head_pitch, pose.head_yaw, 0.0)
	arm_l_pivot.rotation = Vector3(-pose.arm_l_pitch, pose.arm_l_yaw, 0.0)
	arm_r_pivot.rotation = Vector3(-pose.arm_r_pitch, pose.arm_r_yaw, 0.0)
	leg_l_pivot.rotation.x = -pose.leg_l_pitch
	leg_r_pivot.rotation.x = -pose.leg_r_pitch

	# Shoulder pod dramatic firing recoil kick
	shoulder_pod.position = _pod_base_pos + Vector3(0.0, 0.0, pose.pod_recoil * 0.22)

	# Melee weapon dynamic extension & energy boost!
	if _melee_id == "PILE_BUNKER" and melee_piston != null:
		var thrust := 0.0
		if pose.melee_charge > 0.0:
			thrust = -0.20 * pose.melee_charge
		elif pose.melee_swing > 0.0:
			thrust = 0.72 * pose.melee_swing
		melee_piston.position.z = _piston_base_z - thrust
	elif melee_holder != null:
		var sc_z := 1.0 + pose.melee_charge * 0.45 + pose.melee_swing * 0.95
		melee_holder.scale = Vector3(1.0 + pose.melee_swing * 0.35, 1.0 + pose.melee_swing * 0.35, sc_z)

	var charge := clampf(maxf(maxf(pose.melee_charge, pose.melee_swing), pose.pod_recoil), 0.0, 1.0)
	_mat_glow.albedo_color = _glow_color.lightened(0.25 + 0.58 * charge)
	_mat_glow.emission_energy_multiplier = 0.38 + 0.72 * charge

	var pulse := 0.92 + 0.09 * sin(float(frame_idx) * 0.97 + float(seat) * 2.1)
	var pwr := pose.booster_power * pulse
	for fl in booster_flames:
		fl.visible = pwr > 0.08
		if fl.visible:
			fl.scale = Vector3(0.85 + pwr * 0.22, pwr * 1.05, 0.85 + pwr * 0.22)

	# Expressive visor eyes
	eyes_normal.visible = pose.expression == 0
	eyes_intense.visible = pose.expression == 1
	eyes_stagger.visible = pose.expression == 2
	eyes_happy.visible = pose.expression == 3

	# Guard dome
	guard_dome.visible = pose.guard_alpha > 0.02
	if guard_dome.visible:
		_guard_mat.set_shader_parameter("strength", pose.guard_alpha)

	# Sleek Cyber-Overload Red Aura around staggered mech (clean, no clunky vertical pillar!)
	stagger_beacon.visible = pose.staggered
	stagger_halo.visible = pose.staggered
	if pose.staggered:
		var blink := 0.50 + 0.50 * sin(float(frame_idx) * 0.39)
		stagger_aura_mat.albedo_color.a = 0.06 + 0.08 * blink
		stagger_aura_mat.emission_energy_multiplier = 0.32 + 0.24 * blink
		stagger_shell_mat.albedo_color.a = 0.035 + 0.045 * blink
		stagger_shell_mat.emission_energy_multiplier = 0.28 + 0.24 * blink
		var sh_sc := 0.96 + 0.10 * blink
		stagger_shell.scale = Vector3(sh_sc, sh_sc, sh_sc)
		stagger_ring_outer.scale = Vector3(1.0 + 0.12 * blink, 0.25, 1.0 + 0.12 * blink)
		stagger_ring_inner.rotation.y = float(frame_idx) * 0.18
		stagger_arc_a.rotation.y = float(frame_idx) * 0.26
		stagger_arc_b.rotation.y = -float(frame_idx) * 0.30
		stagger_halo.rotation.y = -float(frame_idx) * 0.24

	slow_ring.visible = pose.slowed
	if slow_ring.visible:
		slow_ring.rotation.y = -float(frame_idx) * 0.16

	cast_ring.visible = pose.cast_charge > 0.02
	if cast_ring.visible:
		var s := lerpf(1.65, 0.88, pose.cast_charge)
		cast_ring.scale = Vector3(s, 1.0, s)

	var overload := (0.32 + 0.21 * sin(float(frame_idx) * 0.39)) if pose.staggered else 0.0
	var signals := Vector3(clampf(pose.flash, 0.0, 1.0), 1.0 if pose.qb_iframe else 0.0, overload)
	if signals != _last_signals:
		for mat in _flash_mats:
			mat.set_shader_parameter("signals", signals)
		_last_signals = signals


func _make_mech_mat(paint: Color, mid: Color, shade: Color, edge: Color, lacquer: float, weight: float) -> ShaderMaterial:
	var mat := ShaderMaterial.new()
	mat.shader = CEL
	mat.set_shader_parameter("lit_paint", paint)
	mat.set_shader_parameter("half_paint", mid)
	mat.set_shader_parameter("shade_paint", shade)
	mat.set_shader_parameter("edge_paint", edge)
	mat.set_shader_parameter("lacquer", lacquer)
	var outline := ShaderMaterial.new()
	outline.shader = INK
	outline.set_shader_parameter("ink", OUTLINE_INK)
	outline.set_shader_parameter("weight", weight)
	mat.next_pass = outline
	_flash_mats.append(mat)
	return mat


func _make_emit_mat(col: Color, energy: float) -> StandardMaterial3D:
	var mat := StandardMaterial3D.new()
	mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	mat.albedo_color = col
	mat.emission_enabled = true
	mat.emission = col
	mat.emission_energy_multiplier = energy
	return mat


func _part_capsule(radius: float, height: float, mat: Material, shadow := true) -> MeshInstance3D:
	var mesh := CapsuleMesh.new()
	mesh.radius = radius
	mesh.height = height
	mesh.radial_segments = 12
	mesh.rings = 5
	var mi := MeshInstance3D.new()
	mi.mesh = mesh
	mi.material_override = mat
	if not shadow:
		mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	return mi


func _part_box(sz: Vector3, mat: Material, shadow := true) -> MeshInstance3D:
	var mesh := BoxMesh.new()
	mesh.size = sz
	var mi := MeshInstance3D.new()
	mi.mesh = mesh
	mi.material_override = mat
	if not shadow:
		mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	return mi
