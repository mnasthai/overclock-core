extends Node3D
## An illustrated orbital service dock. The stage paint is projected from the
## replay grid in rest space so its markings break up with the collapsing deck.

const Replay := preload("res://m1_replay.gd")
const DeckPaint := preload("res://deck_plates.gdshader")
const BulkheadPaint := preload("res://deck_bulkhead.gdshader")
const FogVolumeShader := preload("res://fog_volume.gdshader")
const FocusHoloShader := preload("res://focus_holo.gdshader")
const OrbitalSky := preload("res://orbital_sky.gdshader")
const Facade := preload("res://orbital_facade.gdshader")
const STEP_RATE := 20.0
const DROP_GRAVITY := 28.0
const WARN_STEPS := 34.0
const COVER_HEIGHT := 1.14
const SKIRT_DEPTH := 2.10
const FOG_LO_Y := 0.26
const FOG_HI_Y := 0.62
const FOG_WALL_H := 0.78
const FOCUS_WALL_H := 1.05
const NEIGHBORS := [Vector2i.LEFT, Vector2i.RIGHT, Vector2i.UP, Vector2i.DOWN]

enum Phase { REST, ALERT, DROP, GONE }
enum Metal { INK, GIRDER, FLANGE, COLLECTOR, GLASS, DIODE, BEACON, MAGENTA, WINDOW, FACADE, FAR_STEEL }
const STATION_PALETTE := [
	Color("#101123"), Color("#1d2339"), Color("#333449"), Color("#282443"),
	Color("#38374f"), Color("#438697"), Color("#ab7061"), Color("#c15a9e"),
	Color("#54a4b8"), Color("#171a32"), Color("#29223c")
]

class Plate:
	var index: int
	var cover := -1
	var fog_lo := -1
	var fog_hi := -1
	var fog_walls := PackedInt32Array()
	var fog_wall_dirs := PackedInt32Array()
	var focus_walls := PackedInt32Array()
	var focus_wall_dirs := PackedInt32Array()
	var origin: Vector3
	var spin: Vector3
	var delay: float

class FocusCluster:
	var center: Vector3
	var radius: float
	var size_xz: Vector2
	var min_wave: int
	var root: Node3D
	var outer_ring: MeshInstance3D
	var inner_ring: MeshInstance3D
	var sparks: Array[MeshInstance3D] = []

var replay: Replay
var cell_m: float
var field_w_m: float
var field_h_m: float
var _deck_mat: ShaderMaterial
var _fog_mat: ShaderMaterial
var _focus_mat: ShaderMaterial
var _tiles: MultiMesh
var _skirt: MultiMesh
var _covers: MultiMesh
var _fog_fx: MultiMesh
var _focus_fx: MultiMesh
var _focus_clusters: Array[FocusCluster] = []
var _bands: Array[Array] = []
var _last_phase := PackedInt32Array()
var _batches: Dictionary = {}
var _reactor: Node3D
var _tram: Node3D
var _track_radius := Vector2.ZERO


func build(data: Replay) -> void:
	replay = data
	cell_m = float(replay.cfg.CELL) / 1000.0
	field_w_m = float(replay.cfg.W) / 1000.0
	field_h_m = float(replay.cfg.H) / 1000.0
	_build_sky_and_lights()
	_build_deck()
	_build_orbital_dock()


func _build_sky_and_lights() -> void:
	var sky_m := ShaderMaterial.new()
	sky_m.shader = OrbitalSky
	var sky := Sky.new()
	sky.sky_material = sky_m
	var env := Environment.new()
	env.background_mode = Environment.BG_SKY
	env.sky = sky
	env.ambient_light_source = Environment.AMBIENT_SOURCE_COLOR
	env.ambient_light_color = Color("#9fadc9")
	env.ambient_light_energy = 0.52
	env.tonemap_mode = Environment.TONE_MAPPER_FILMIC
	env.tonemap_exposure = 1.0
	var world := WorldEnvironment.new()
	world.environment = env
	add_child(world)

	var key := DirectionalLight3D.new()
	key.light_color = Color("#fff0df")
	key.light_energy = 1.02
	key.rotation_degrees = Vector3(-52.0, -34.0, 0.0)
	key.shadow_enabled = true
	key.shadow_blur = 0.8
	key.shadow_bias = 0.065
	key.shadow_normal_bias = 1.55
	key.directional_shadow_mode = DirectionalLight3D.SHADOW_ORTHOGONAL
	key.directional_shadow_max_distance = 53.0
	add_child(key)
	var rim := DirectionalLight3D.new()
	rim.light_color = Color("#9faee8")
	rim.light_energy = 0.25
	rim.rotation_degrees = Vector3(-25.0, 137.0, 0.0)
	add_child(rim)


func _surface(shader: Shader) -> ShaderMaterial:
	var mat := ShaderMaterial.new()
	mat.shader = shader
	mat.set_shader_parameter("grid_size", Vector2(replay.cols, replay.rows))
	mat.set_shader_parameter("cell_size", cell_m)
	return mat


func _multimesh(mesh: Mesh, material: Material, count: int, casts_shadow := true) -> MultiMesh:
	var mm := MultiMesh.new()
	mm.transform_format = MultiMesh.TRANSFORM_3D
	mm.use_colors = true
	mm.use_custom_data = true
	mm.mesh = mesh
	mm.instance_count = count
	var view := MultiMeshInstance3D.new()
	view.multimesh = mm
	view.material_override = material
	if not casts_shadow:
		view.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	add_child(view)
	return mm


func _terrain_at(pos: Vector2i) -> String:
	if pos.x < 0 or pos.y < 0 or pos.x >= replay.cols or pos.y >= replay.rows:
		return "~"
	return replay.terrain[pos.y][pos.x]


func _build_deck() -> void:
	for j in range(7):
		_bands.append([])
		_last_phase.append(-1)
	var meta := PackedColorArray()
	var cover_meta := PackedColorArray()
	var fog_meta := PackedColorArray()
	var focus_meta := PackedColorArray()
	var center := Vector2(field_w_m, field_h_m) * 0.5
	for row in range(replay.rows):
		for col in range(replay.cols):
			var ch := replay.terrain[row][col]
			if ch == "~":
				continue
			var wave := replay.waves[row][col]
			var band := 0 if wave == "." else int(wave) + 1
			var p := Plate.new()
			p.index = meta.size()
			var rest := (Vector2(col, row) + Vector2(0.5, 0.5)) * cell_m
			p.origin = Vector3(rest.x, 0.0, rest.y)
			var seed_f := float(((col * 73856093) ^ (row * 19349663)) & 1023) / 1023.0
			p.delay = clampf(1.0 - rest.distance_to(center) / maxf(1.0, center.length()), 0.0, 1.0) * 0.22 + seed_f * 0.14
			p.spin = Vector3(lerpf(-2.6, 2.6, seed_f), lerpf(-1.4, 1.4, fmod(seed_f * 3.7, 1.0)), lerpf(-2.6, 2.6, fmod(seed_f * 5.3, 1.0)))
			var pit_edges := 0
			var type_edges := 0
			for n in range(NEIGHBORS.size()):
				var neighbor := _terrain_at(Vector2i(col, row) + NEIGHBORS[n])
				if neighbor == "~":
					pit_edges |= 1 << n
				if neighbor != ch:
					type_edges |= 1 << n
			var material_id := 1 if ch == "\"" else (2 if ch == "*" else 0)
			var cell_x := float(col) / maxf(1.0, replay.cols - 1.0)
			var cell_z := float(row) / maxf(1.0, replay.rows - 1.0)
			meta.append(Color(cell_x, cell_z, float(pit_edges) / 15.0, float((type_edges << 2) | material_id) / 255.0))
			if ch == "#":
				p.cover = cover_meta.size()
				cover_meta.append(Color(cell_x, cell_z, float(type_edges) / 15.0, 0.0))
			elif ch == "\"":
				p.fog_lo = fog_meta.size()
				fog_meta.append(Color(0.0, 0.95, 0.0, 0.0))
				p.fog_hi = fog_meta.size()
				fog_meta.append(Color(0.0, 0.58, 0.0, 0.0))
				for n in range(NEIGHBORS.size()):
					if (type_edges & (1 << n)) != 0:
						p.fog_walls.append(fog_meta.size())
						p.fog_wall_dirs.append(n)
						fog_meta.append(Color(1.0, 1.0, 0.0, 0.0))
			elif ch == "*":
				for n in range(NEIGHBORS.size()):
					if (type_edges & (1 << n)) != 0:
						p.focus_walls.append(focus_meta.size())
						p.focus_wall_dirs.append(n)
						focus_meta.append(Color(0.0, 1.0, 0.0, 0.0))
			_bands[band].append(p)

	var tile := BoxMesh.new()
	# Shared edges must meet exactly. A sub-pixel gap becomes dotted ink across
	# the continuous surface at an oblique camera angle; the shader draws the seams.
	tile.size = Vector3(cell_m, 0.14, cell_m)
	_deck_mat = _surface(DeckPaint)
	_tiles = _multimesh(tile, _deck_mat, meta.size(), false)
	var slab := BoxMesh.new()
	slab.size = Vector3(cell_m * 0.998, SKIRT_DEPTH, cell_m * 0.998)
	var skirt_mat := _surface(BulkheadPaint)
	skirt_mat.set_shader_parameter("deck_skirt", true)
	_skirt = _multimesh(slab, skirt_mat, meta.size(), false)
	_covers = _multimesh(_cover_mesh(), _surface(BulkheadPaint), cover_meta.size())
	for i in range(meta.size()):
		_tiles.set_instance_custom_data(i, meta[i])
		_skirt.set_instance_custom_data(i, meta[i])
	for i in range(cover_meta.size()):
		_covers.set_instance_custom_data(i, cover_meta[i])

	var unit_quad := QuadMesh.new()
	unit_quad.size = Vector2(1.0, 1.0)
	_fog_mat = ShaderMaterial.new()
	_fog_mat.shader = FogVolumeShader
	_fog_mat.render_priority = -2
	if fog_meta.size() > 0:
		_fog_fx = _multimesh(unit_quad, _fog_mat, fog_meta.size(), false)
		for i in range(fog_meta.size()):
			_fog_fx.set_instance_custom_data(i, fog_meta[i])

	_focus_mat = ShaderMaterial.new()
	_focus_mat.shader = FocusHoloShader
	_focus_mat.render_priority = -1
	if focus_meta.size() > 0:
		_focus_fx = _multimesh(unit_quad, _focus_mat, focus_meta.size(), false)
		for i in range(focus_meta.size()):
			_focus_fx.set_instance_custom_data(i, focus_meta[i])

	_build_focus_clusters()
	update_collapse(0.0, -1, {})


func _wall_local_transform(dir_idx: int, height: float) -> Transform3D:
	var half := cell_m * 0.5
	var sc := Basis.from_scale(Vector3(cell_m, height, 1.0))
	match dir_idx:
		0: return Transform3D(Basis(Vector3.UP, PI * 0.5) * sc, Vector3(-half, height * 0.5, 0.0))
		1: return Transform3D(Basis(Vector3.UP, PI * 0.5) * sc, Vector3(half, height * 0.5, 0.0))
		2: return Transform3D(sc, Vector3(0.0, height * 0.5, -half))
		_: return Transform3D(sc, Vector3(0.0, height * 0.5, half))


func _build_focus_clusters() -> void:
	_focus_clusters.clear()
	var visited := {}
	var ring_mat := StandardMaterial3D.new()
	ring_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	ring_mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	ring_mat.blend_mode = BaseMaterial3D.BLEND_MODE_ADD
	ring_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	ring_mat.depth_draw_mode = BaseMaterial3D.DEPTH_DRAW_DISABLED
	ring_mat.albedo_color = Color(0.28, 0.96, 1.0, 0.85)
	ring_mat.render_priority = -1

	var pylon_mat := StandardMaterial3D.new()
	pylon_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	pylon_mat.albedo_color = Color(0.55, 0.98, 1.0, 1.0)

	var spark_mat := StandardMaterial3D.new()
	spark_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	spark_mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	spark_mat.blend_mode = BaseMaterial3D.BLEND_MODE_ADD
	spark_mat.depth_draw_mode = BaseMaterial3D.DEPTH_DRAW_DISABLED
	spark_mat.albedo_color = Color(0.75, 0.99, 1.0, 0.92)
	spark_mat.render_priority = -1

	var spark_mesh := BoxMesh.new()
	spark_mesh.size = Vector3(0.065, 0.24, 0.065)
	var pylon_mesh := BoxMesh.new()
	pylon_mesh.size = Vector3(0.11, 0.28, 0.11)

	for r in range(replay.rows):
		for c in range(replay.cols):
			var key := Vector2i(c, r)
			if replay.terrain[r][c] != "*" or visited.has(key):
				continue
			var queue: Array[Vector2i] = [key]
			visited[key] = true
			var min_c := c
			var max_c := c
			var min_r := r
			var max_r := r
			var max_wave := -1
			var has_perm := false
			while not queue.is_empty():
				var cur: Vector2i = queue.pop_front()
				min_c = mini(min_c, cur.x)
				max_c = maxi(max_c, cur.x)
				min_r = mini(min_r, cur.y)
				max_r = maxi(max_r, cur.y)
				var wch: String = replay.waves[cur.y][cur.x]
				if wch == ".":
					has_perm = true
				else:
					max_wave = maxi(max_wave, int(wch))
				for d: Vector2i in NEIGHBORS:
					var nxt := cur + d
					if nxt.x >= 0 and nxt.x < replay.cols and nxt.y >= 0 and nxt.y < replay.rows:
						if replay.terrain[nxt.y][nxt.x] == "*" and not visited.has(nxt):
							visited[nxt] = true
							queue.append(nxt)

			var fc := FocusCluster.new()
			var cx := (float(min_c + max_c + 1) * 0.5) * cell_m
			var cz := (float(min_r + max_r + 1) * 0.5) * cell_m
			var wx := float(max_c - min_c + 1) * cell_m
			var wz := float(max_r - min_r + 1) * cell_m
			fc.center = Vector3(cx, 0.0, cz)
			fc.size_xz = Vector2(wx, wz)
			fc.radius = minf(wx, wz) * 0.42
			fc.min_wave = 99 if has_perm else max_wave

			var root := Node3D.new()
			root.position = fc.center
			add_child(root)
			fc.root = root

			# Rotating outer cryo ring
			var outer_t := TorusMesh.new()
			outer_t.inner_radius = maxf(0.18, fc.radius * 0.82)
			outer_t.outer_radius = maxf(0.24, fc.radius * 0.96)
			outer_t.rings = 16
			outer_t.ring_segments = 8
			var outer_mi := MeshInstance3D.new()
			outer_mi.mesh = outer_t
			outer_mi.material_override = ring_mat
			outer_mi.position = Vector3(0.0, 0.14, 0.0)
			outer_mi.scale = Vector3(1.0, 0.35, 1.0)
			outer_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			root.add_child(outer_mi)
			fc.outer_ring = outer_mi

			# Elevated counter-rotating inner hologram ring
			var inner_t := TorusMesh.new()
			inner_t.inner_radius = maxf(0.10, fc.radius * 0.44)
			inner_t.outer_radius = maxf(0.15, fc.radius * 0.56)
			inner_t.rings = 12
			inner_t.ring_segments = 6
			var inner_mi := MeshInstance3D.new()
			inner_mi.mesh = inner_t
			inner_mi.material_override = ring_mat
			inner_mi.position = Vector3(0.0, 0.46, 0.0)
			inner_mi.scale = Vector3(1.0, 0.35, 1.0)
			inner_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
			root.add_child(inner_mi)
			fc.inner_ring = inner_mi

			# Four corner radiator emitter pylons
			for sx in [-1.0, 1.0]:
				for sz in [-1.0, 1.0]:
					var py := MeshInstance3D.new()
					py.mesh = pylon_mesh
					py.material_override = pylon_mat
					py.position = Vector3(sx * (wx * 0.5 - 0.09), 0.14, sz * (wz * 0.5 - 0.09))
					py.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
					root.add_child(py)

			# Rising deterministic cooling energy sparks
			for k in range(6):
				var sp := MeshInstance3D.new()
				sp.mesh = spark_mesh
				sp.material_override = spark_mat
				sp.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
				root.add_child(sp)
				fc.sparks.append(sp)

			_focus_clusters.append(fc)


# An eight-sided stamping with a continuous bevel across its upper edge.
func _cover_mesh() -> ArrayMesh:
	var half_side := cell_m * 0.498
	var chamfer := minf(0.052, half_side * 0.20)
	var inset := chamfer * 0.69
	var loop := PackedVector2Array([
		Vector2(-half_side + chamfer, -half_side), Vector2(half_side - chamfer, -half_side),
		Vector2(half_side, -half_side + chamfer), Vector2(half_side, half_side - chamfer),
		Vector2(half_side - chamfer, half_side), Vector2(-half_side + chamfer, half_side),
		Vector2(-half_side, half_side - chamfer), Vector2(-half_side, -half_side + chamfer)
	])
	var st := SurfaceTool.new()
	st.begin(Mesh.PRIMITIVE_TRIANGLES)
	var bottom := -COVER_HEIGHT * 0.5
	var top := -bottom
	var ring_scale := [1.0, 1.0, (half_side - inset) / half_side]
	var ring_y := [bottom, top - 0.072, top]
	for level in range(2):
		for i in range(8):
			var a: Vector2 = loop[i] * float(ring_scale[level])
			var b: Vector2 = loop[(i + 1) % 8] * float(ring_scale[level])
			var c: Vector2 = loop[(i + 1) % 8] * float(ring_scale[level + 1])
			var d: Vector2 = loop[i] * float(ring_scale[level + 1])
			var va := Vector3(a.x, float(ring_y[level]), a.y)
			var vb := Vector3(b.x, float(ring_y[level]), b.y)
			var vc := Vector3(c.x, float(ring_y[level + 1]), c.y)
			var vd := Vector3(d.x, float(ring_y[level + 1]), d.y)
			var normal := (vc - va).cross(vb - va).normalized()
			for point: Vector3 in [va, vb, vc, va, vc, vd]:
				st.set_normal(normal)
				st.add_vertex(point)
	for i in range(8):
		var a := loop[i] * float(ring_scale[2])
		var b := loop[(i + 1) % 8] * float(ring_scale[2])
		for point: Vector3 in [Vector3.UP * top, Vector3(a.x, top, a.y), Vector3(b.x, top, b.y)]:
			st.set_normal(Vector3.UP)
			st.add_vertex(point)
		for point: Vector3 in [Vector3.UP * bottom, Vector3(loop[(i + 1) % 8].x, bottom, loop[(i + 1) % 8].y), Vector3(loop[i].x, bottom, loop[i].y)]:
			st.set_normal(Vector3.DOWN)
			st.add_vertex(point)
	return st.commit()


func update_collapse(gt: float, active_wave: int, shrink_step_by_wave: Dictionary) -> void:
	var sim_time := gt / STEP_RATE
	if _deck_mat:
		_deck_mat.set_shader_parameter("sim_time", sim_time)
	if _fog_mat:
		_fog_mat.set_shader_parameter("sim_time", sim_time)
	if _focus_mat:
		_focus_mat.set_shader_parameter("sim_time", sim_time)

	var horiz_basis := Basis(Vector3.RIGHT, -PI * 0.5) * Basis.from_scale(Vector3(cell_m, cell_m, 1.0))
	for band in range(_bands.size()):
		var wave := band - 1
		var drop_step := float(shrink_step_by_wave.get(wave, int(replay.cfg.SHRINK_START) + wave * int(replay.cfg.SHRINK_EVERY)))
		var phase := Phase.REST
		if wave >= 0 and wave <= active_wave:
			phase = Phase.GONE if gt >= drop_step + STEP_RATE * 2.1 else Phase.DROP
		elif wave >= 0 and wave == active_wave + 1 and gt >= drop_step - WARN_STEPS and gt < drop_step:
			phase = Phase.ALERT
		if phase == _last_phase[band] and (phase == Phase.REST or phase == Phase.GONE):
			continue
		_last_phase[band] = phase
		var warning := clampf((gt - drop_step + WARN_STEPS) / WARN_STEPS, 0.0, 1.0)
		var pulse := 0.65 + 0.34 * sin(gt * 0.86)
		for plate: Plate in _bands[band]:
			var transform := Transform3D(Basis.IDENTITY, plate.origin)
			var glow := 0.0
			match phase:
				Phase.ALERT:
					glow = warning * pulse
					transform.origin.y += sin(gt * 4.4 + float(plate.index) * 0.7) * 0.028 * warning
				Phase.DROP:
					var t := maxf(0.0, (gt - drop_step) / STEP_RATE - plate.delay)
					var shrink := clampf(1.0 - maxf(0.0, t - 0.75) * 1.5, 0.001, 1.0)
					transform.basis = Basis.from_euler(plate.spin * t).scaled(Vector3.ONE * shrink)
					transform.origin.y -= 0.5 * DROP_GRAVITY * t * t
					glow = clampf(1.0 - t * 1.2, 0.0, 1.0)
				Phase.GONE:
					transform.basis = Basis.from_scale(Vector3.ONE * 0.001)
					transform.origin.y = -70.0
			var ink := Color(glow, 0.0, 0.0, 1.0)
			_tiles.set_instance_transform(plate.index, transform.translated_local(Vector3.DOWN * 0.07))
			_tiles.set_instance_color(plate.index, ink)
			_skirt.set_instance_transform(plate.index, transform.translated_local(Vector3.DOWN * (0.14 + SKIRT_DEPTH * 0.5)))
			_skirt.set_instance_color(plate.index, ink)
			if plate.cover >= 0:
				_covers.set_instance_transform(plate.cover, transform.translated_local(Vector3.UP * COVER_HEIGHT * 0.5))
				_covers.set_instance_color(plate.cover, ink)
			if _fog_fx and plate.fog_lo >= 0:
				var fx_t := transform
				var fx_color := Color(glow, 0.0, 0.0, 1.0)
				if phase == Phase.DROP or phase == Phase.GONE:
					fx_t = Transform3D(Basis.from_scale(Vector3.ONE * 0.001), Vector3(0.0, -70.0, 0.0))
					fx_color = Color(1.0, 0.0, 0.0, 1.0)
				_fog_fx.set_instance_transform(plate.fog_lo, fx_t * Transform3D(horiz_basis, Vector3(0.0, FOG_LO_Y, 0.0)))
				_fog_fx.set_instance_color(plate.fog_lo, fx_color)
				_fog_fx.set_instance_transform(plate.fog_hi, fx_t * Transform3D(horiz_basis, Vector3(0.0, FOG_HI_Y, 0.0)))
				_fog_fx.set_instance_color(plate.fog_hi, fx_color)
				for wi in range(plate.fog_walls.size()):
					var idx := plate.fog_walls[wi]
					_fog_fx.set_instance_transform(idx, fx_t * _wall_local_transform(plate.fog_wall_dirs[wi], FOG_WALL_H))
					_fog_fx.set_instance_color(idx, fx_color)
			if _focus_fx and plate.focus_walls.size() > 0:
				var fx_t := transform
				var fx_color := Color(glow, 0.0, 0.0, 1.0)
				if phase == Phase.DROP or phase == Phase.GONE:
					fx_t = Transform3D(Basis.from_scale(Vector3.ONE * 0.001), Vector3(0.0, -70.0, 0.0))
					fx_color = Color(1.0, 0.0, 0.0, 1.0)
				for wi in range(plate.focus_walls.size()):
					var idx := plate.focus_walls[wi]
					_focus_fx.set_instance_transform(idx, fx_t * _wall_local_transform(plate.focus_wall_dirs[wi], FOCUS_WALL_H))
					_focus_fx.set_instance_color(idx, fx_color)

	for ci in range(_focus_clusters.size()):
		var fc := _focus_clusters[ci]
		var gone := fc.min_wave <= active_wave
		fc.root.visible = not gone
		if gone:
			continue
		fc.outer_ring.rotation.y = sim_time * 1.15 + float(ci) * 0.8
		fc.inner_ring.rotation.y = -sim_time * 1.85 - float(ci) * 0.5
		var bob := sin(sim_time * 3.4 + float(ci)) * 0.055
		fc.inner_ring.position.y = 0.46 + bob
		var half_x := fc.size_xz.x * 0.36
		var half_z := fc.size_xz.y * 0.36
		for si in range(fc.sparks.size()):
			var sp := fc.sparks[si]
			var phase_f := fmod(sim_time * 0.72 + float(si) / float(fc.sparks.size()) + float(ci) * 0.17, 1.0)
			var ang := float(si) * TAU / float(fc.sparks.size()) + sim_time * 0.55
			sp.position = Vector3(cos(ang) * half_x, 0.15 + phase_f * 1.20, sin(ang) * half_z)
			var sc_f := sin(phase_f * PI)
			sp.scale = Vector3(0.75 + 0.5 * sc_f, maxf(0.05, sc_f * 1.35), 0.75 + 0.5 * sc_f)

	if _reactor:
		_reactor.rotation.y = sim_time * 0.042
	if _tram:
		var angle := -1.84 + sim_time * 0.043
		_tram.position = Vector3(field_w_m * 0.5 + cos(angle) * _track_radius.x, -1.74, field_h_m * 0.5 + sin(angle) * _track_radius.y)
		_tram.rotation.y = atan2(-sin(angle) * _track_radius.x, cos(angle) * _track_radius.y)


func _box(pos: Vector3, size: Vector3, finish: Metal, rot := Basis.IDENTITY) -> void:
	if not _batches.has(finish):
		_batches[finish] = []
	_batches[finish].append(Transform3D(rot * Basis.from_scale(size), pos))


func _beam(a: Vector3, b: Vector3, width: float, height: float, finish: Metal) -> void:
	var dir := (b - a).normalized()
	var up := Vector3.FORWARD if absf(dir.y) > 0.999 else Vector3.UP
	_box((a + b) * 0.5, Vector3(width, height, a.distance_to(b)), finish, Basis.looking_at(dir, up))


func _flush_structure(parent: Node3D) -> void:
	for finish: int in _batches:
		var parts: Array = _batches[finish]
		var mat := StandardMaterial3D.new()
		mat.albedo_color = STATION_PALETTE[finish]
		mat.roughness = 1.0
		mat.metallic_specular = 0.0
		if finish in [Metal.DIODE, Metal.BEACON, Metal.MAGENTA, Metal.WINDOW]:
			mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		var mesh := BoxMesh.new()
		mesh.material = mat
		if finish == Metal.FACADE:
			var windows := ShaderMaterial.new()
			windows.shader = Facade
			windows.set_shader_parameter("dock_center", Vector2(field_w_m, field_h_m) * 0.5)
			mesh.material = windows
		var mm := MultiMesh.new()
		mm.transform_format = MultiMesh.TRANSFORM_3D
		mm.mesh = mesh
		mm.instance_count = parts.size()
		for i in range(parts.size()):
			mm.set_instance_transform(i, parts[i])
		var node := MultiMeshInstance3D.new()
		node.multimesh = mm
		node.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		parent.add_child(node)
	_batches.clear()


func _build_orbital_dock() -> void:
	var hub := Vector3(field_w_m * 0.5, 0.0, field_h_m * 0.5)
	var rx := field_w_m * 0.5 + 4.6
	var rz := field_h_m * 0.5 + 3.4
	var sections := 52
	# The salvage rail and its recessed sleepers describe the depth of the shaft.
	for i in range(sections):
		var t := TAU * float(i) / sections
		var next_t := TAU * float(i + 1) / sections
		var dir := Vector3(cos(t), 0, sin(t))
		var next_dir := Vector3(cos(next_t), 0, sin(next_t))
		var a := hub + Vector3(rx * dir.x, -4.8, rz * dir.z)
		var b := hub + Vector3(rx * next_dir.x, -4.8, rz * next_dir.z)
		_beam(a, b, 0.69, 0.41, Metal.GIRDER)
		_beam(a + dir * 0.49, b + next_dir * 0.49, 0.12, 0.31, Metal.FLANGE)
		if i % 5 == 0:
			var outer := a + dir * 2.1 - Vector3.UP * 1.20
			_beam(a - Vector3.UP * 0.21, outer, 0.46, 0.33, Metal.INK)
			_beam(outer, b + next_dir * 0.28, 0.12, 0.12, Metal.FLANGE)
		if i % 8 in [0, 1]:
			_beam(a + Vector3.UP * 0.24, b + Vector3.UP * 0.24, 0.065, 0.032, Metal.DIODE)

	# Four docking shoes, with laminated collector wings. All near structures
	# terminate below deck level, including those on the camera side of the map.
	for corner in range(4):
		var sx := -1.0 if (corner & 1) == 0 else 1.0
		var sz := -1.0 if (corner & 2) == 0 else 1.0
		var shoe := hub + Vector3((field_w_m * 0.5 + 3.0) * sx, -4.1, (field_h_m * 0.5 + 2.2) * sz)
		_box(shoe, Vector3(2.65, 1.5, 2.12), Metal.FACADE)
		_box(shoe + Vector3.UP * 0.83, Vector3(2.82, 0.20, 2.22), Metal.FLANGE)
		_box(shoe + Vector3(0.0, 1.01, 0.16 * sz), Vector3(1.98, 0.23, 1.15), Metal.INK)
		for slot in range(4):
			_box(shoe + Vector3(-0.59 + slot * 0.38, 1.142, 0.16 * sz), Vector3(0.15, 0.036, 0.78), Metal.GLASS)
		_box(shoe + Vector3(1.04 * sx, 0.975, -0.58 * sz), Vector3(0.35, 0.075, 0.18), Metal.BEACON)
		var axis := Basis(Vector3.UP, -sx * sz * 0.22) * Basis(Vector3.FORWARD, sx * 0.12)
		var root := shoe + Vector3(3.0 * sx, -0.69, 2.1 * sz)
		for side in [-1.0, 1.0]:
			var wing := root + axis * Vector3(0.0, 0.0, 1.08 * float(side))
			_box(wing, Vector3(4.35, 0.17, 1.88), Metal.GIRDER, axis)
			_box(wing + axis * Vector3.UP * 0.10, Vector3(4.06, 0.065, 1.58), Metal.COLLECTOR, axis)
			for bus in range(6):
				_box(wing + axis * Vector3(-1.55 + bus * 0.61, 0.145, 0.0), Vector3(0.045, 0.029, 1.52), Metal.GLASS, axis)
			_beam(wing - Vector3(sx * 1.65, 0.22, 0.0), shoe - Vector3.UP * 0.58, 0.14, 0.21, Metal.INK)

	# Low silhouettes of service blocks on a second, distant orbital level.
	for i in range(20):
		var a := TAU * float(i) / 20.0 + 0.16
		var dist := 6.0 + float((i * 7) % 5)
		var radial := Vector3(cos(a), 0.0, sin(a))
		var pos := hub + Vector3((rx + dist) * radial.x, -11.4, (rz + dist) * radial.z)
		var rot := Basis(Vector3.UP, -a + 0.25)
		var ht := 3.8 + float((i * 3) % 8) * 0.65
		_box(pos, Vector3(3.15, ht, 3.9), Metal.FACADE, rot)
		var roof := pos + Vector3.UP * ht * 0.5
		_box(roof, Vector3(3.46, 0.40, 4.18), Metal.GIRDER, rot)
		_box(roof + Vector3.UP * 0.56, Vector3(1.52, 0.72, 2.38), Metal.COLLECTOR, rot)
		if i % 3 != 1:
			_box(roof + rot * Vector3(0.74, 0.98, -0.80), Vector3(0.11, 1.82, 0.11), Metal.FLANGE)
			_box(roof + rot * Vector3(0.74, 1.96, -0.80), Vector3(0.095, 0.10, 0.095), Metal.BEACON)
	_build_city(hub, rx, rz)
	_flush_structure(self)

	_reactor = Node3D.new()
	_reactor.position = hub + Vector3.DOWN * 9.4
	add_child(_reactor)
	var radius := minf(rx, rz) * 0.94
	for i in range(32):
		var a := float(i) * TAU / 32.0
		var b := float(i + 1) * TAU / 32.0
		var p0 := Vector3(cos(a), 0.0, sin(a)) * radius
		var p1 := Vector3(cos(b), 0.0, sin(b)) * radius
		_beam(p0, p1, 0.73, 0.27, Metal.GIRDER)
		if i % 8 < 3:
			_beam(p0 + Vector3.UP * 0.16, p1 + Vector3.UP * 0.16, 0.09, 0.03, Metal.DIODE)
		if i % 4 == 0:
			_beam(p0 * 0.58 - Vector3.UP * 0.83, p0 * 1.13, 0.38, 0.30, Metal.INK)
	_flush_structure(_reactor)
	_build_tram()
	update_collapse(0.0, -1, {})


# Windows, setbacks, projecting neon blades and aerial walkways break up the
# far-side silhouette. Tall spires sit outside the camera's entire orbit.
func _build_city(hub: Vector3, rx: float, rz: float) -> void:
	_box(hub + Vector3.DOWN * 32.0, Vector3(150.0, 1.0, 150.0), Metal.INK)
	for street in range(-4, 5):
		var offset := float(street) * 9.6
		var pos := hub + Vector3(offset, -29.9, -1.0)
		_box(pos, Vector3(0.28, 0.24, 98.0), Metal.COLLECTOR)
		_box(hub + Vector3(0.0, -28.8, offset), Vector3(105.0, 0.47, 0.80), Metal.GIRDER)
		for block in range(-3, 4):
			var roof := -22.0 + float(absi(street * 7 + block * 5) % 8)
			var base := hub + Vector3(offset + 3.0, roof - 4.5, float(block) * 9.6 + 3.8)
			_box(base, Vector3(4.8, 9.0, 6.3), Metal.FACADE)
			_box(base + Vector3.UP * 4.7, Vector3(5.0, 0.40, 6.5), Metal.GIRDER)
			if (street + block) % 3 == 0:
				_box(base + Vector3(0.0, 4.97, -1.82), Vector3(1.90, 0.14, 0.18), Metal.DIODE)

	# Close service banks below the rim catch overhead shots. Their blue
	# light wells and recessed ventilation slots can be seen from above.
	for i in range(12):
		var a := TAU * float(i) / 12.0 + 0.18
		var radial := Vector3(cos(a), 0.0, sin(a))
		var rot := Basis.looking_at(radial, Vector3.UP)
		var pos := hub + Vector3((rx + 0.68) * radial.x, -7.8, (rz + 0.9) * radial.z)
		_box(pos, Vector3(3.15, 5.1, 2.8), Metal.FACADE, rot)
		var roof := pos + Vector3.UP * 2.66
		_box(roof, Vector3(3.36, 0.25, 3.02), Metal.GIRDER, rot)
		_box(roof + rot * Vector3(-0.40, 0.20, -0.10), Vector3(1.80, 0.12, 1.08), Metal.INK, rot)
		for strip in range(4):
			_box(roof + rot * Vector3(-1.04 + strip * 0.40, 0.28, -0.1), Vector3(0.18, 0.05, 0.72), Metal.DIODE, rot)
		if i % 4 == 1:
			_neon_blade(roof + rot * Vector3(1.35, -0.9, 1.69), rot, 0.61, true)

	# Two architectural depths. Setbacks and off-axis fins draw a varied skyline
	# in silhouette even when reflections and post effects are unavailable.
	for tier in range(2):
		var count := 29 if tier == 0 else 42
		for i in range(count):
			var a := float(i) * TAU / count + 0.12 + 0.065 * tier
			# The two unsheltered approach corridors go through both tiers. Their
			# stepped shoulders expose the orbital horizon from the low hero camera.
			var gap := minf(absf(angle_difference(a, deg_to_rad(-107.0))), absf(angle_difference(a, deg_to_rad(161.0))))
			if gap < 0.225:
				continue
			var skyline := smoothstep(0.225, 0.54, gap)
			var radial := Vector3(cos(a), 0.0, sin(a))
			var rot := Basis.looking_at(radial, Vector3.UP)
			var dist := (13.5 if tier == 0 else 33.0) + float((i * 7) % 6)
			var roof_y := -3.5 + float((i * 7 + tier * 3) % 11) * 0.81 if tier == 0 else 2.0 + float((i * 11) % 13) * 0.94
			roof_y = lerpf(-6.5, roof_y, skyline)
			var width := (3.2 if tier == 0 else 4.1) + float(i % 4) * 0.70
			var depth := 3.15 + float((i * 3) % 4) * 0.52
			var top := hub + Vector3((rx + dist) * radial.x, roof_y, (rz + dist) * radial.z)
			var ht := roof_y + 22.0
			_box(top - Vector3.UP * ht * 0.5, Vector3(width, ht, depth), Metal.FACADE, rot)
			_box(top, Vector3(width + 0.26, 0.40, depth + 0.20), Metal.FAR_STEEL if tier else Metal.GIRDER, rot)
			var side := -1.0 if i % 2 == 0 else 1.0
			var crown := top + rot * Vector3(width * side * 0.16, 0.0, depth * 0.03)
			var spire_height := 0.65 + float(i % 4) * 0.85
			_box(crown + Vector3.UP * spire_height * 0.5, Vector3(width * 0.58, spire_height, depth * 0.73), Metal.FACADE, rot)
			_box(crown + Vector3.UP * spire_height, Vector3(width * 0.61, 0.21, depth * 0.76), Metal.FAR_STEEL if tier else Metal.FLANGE, rot)
			if i % 3 == 1:
				var mast := crown + rot * Vector3(0.45 * side, spire_height, 0.3)
				_beam(mast, mast + Vector3.UP * 2.55, 0.16, 0.16, Metal.GIRDER)
				_box(mast + Vector3.UP * 2.59, Vector3(0.15, 0.12, 0.15), Metal.BEACON)
			elif i % 3 == 0:
				var upper := top + rot * Vector3(-side * width * 0.49, -1.86, 0.0)
				_box(upper, Vector3(0.53, 7.0, depth * 0.60), Metal.GIRDER, rot)
				_box(upper + rot * Vector3(0.0, 1.2, depth * 0.308), Vector3(0.18, 2.8, 0.06), Metal.DIODE, rot)
			if tier == 0 and i % 5 in [0, 2]:
				var sign_center := top + rot * Vector3(width * side * 0.43, -1.60 - float(i % 3) * 0.55, depth * 0.5 + 0.42)
				_neon_blade(sign_center, rot, 0.90 + float(i % 3) * 0.12, i % 5 == 0)
			if tier == 0 and i % 3 == 1:
				var bridge := top + rot * Vector3(width * -0.72, -4.4, -0.85)
				_box(bridge, Vector3(width * 1.44, 0.55, 0.90), Metal.GIRDER, rot)
				_box(bridge + rot * Vector3(0.0, 0.085, 0.48), Vector3(width * 1.19, 0.09, 0.05), Metal.DIODE, rot)

	# Maglev viaduct around the lower service district.
	_track_radius = Vector2(rx + 6.8, rz + 7.0)
	for i in range(64):
		var a := TAU * float(i) / 64.0
		var b := TAU * float(i + 1) / 64.0
		var p0 := hub + Vector3(cos(a) * _track_radius.x, -2.52, sin(a) * _track_radius.y)
		var p1 := hub + Vector3(cos(b) * _track_radius.x, -2.52, sin(b) * _track_radius.y)
		_beam(p0, p1, 1.12, 0.34, Metal.GIRDER)
		_beam(p0 + Vector3.UP * 0.19, p1 + Vector3.UP * 0.19, 0.15, 0.035, Metal.GLASS)
		if i % 4 == 0:
			_box(p0 + Vector3.DOWN * 6.0, Vector3(0.48, 12.0, 0.62), Metal.GIRDER)
		if i % 5 == 1:
			_beam(p0 - Vector3.UP * 0.19, p1 - Vector3.UP * 0.19, 0.08, 0.12, Metal.DIODE)


func _neon_blade(pos: Vector3, rot: Basis, scale_f: float, pink: bool) -> void:
	var color := Metal.MAGENTA if pink else Metal.WINDOW
	var mount := rot * Basis.from_scale(Vector3.ONE * scale_f)
	_box(pos, Vector3(0.98, 4.55, 0.25), Metal.INK, mount)
	_box(pos + mount * Vector3(-0.42, 0.0, 0.151), Vector3(0.085, 4.38, 0.05), color, mount)
	_box(pos + mount * Vector3(0.44, -0.76, 0.151), Vector3(0.06, 2.63, 0.05), color, mount)
	_box(pos + mount * Vector3(-0.07, 2.12, 0.151), Vector3(0.73, 0.09, 0.05), color, mount)
	for i in range(3):
		var p := pos + mount * Vector3(0.06, 1.27 - i * 0.91, 0.17)
		_box(p, Vector3(0.49, 0.12, 0.05), color, mount * Basis(Vector3.BACK, -0.40))
		_box(p + mount * Vector3(0.14, -0.20, 0.0), Vector3(0.11, 0.31, 0.05), color, mount)
	_box(pos + mount * Vector3(0.02, -1.72, 0.16), Vector3(0.39, 0.105, 0.06), color, mount)


func _build_tram() -> void:
	_tram = Node3D.new()
	add_child(_tram)
	for car in range(2):
		var center := Vector3(0.0, 0.0, (float(car) - 0.5) * 1.86)
		_box(center, Vector3(0.83, 0.67, 1.76), Metal.COLLECTOR)
		_box(center + Vector3.UP * 0.36, Vector3(0.75, 0.12, 1.69), Metal.FLANGE)
		for side in [-1.0, 1.0]:
			_box(center + Vector3(float(side) * 0.423, -0.14, 0.0), Vector3(0.038, 0.085, 1.63), Metal.MAGENTA)
			for pane in range(4):
				_box(center + Vector3(float(side) * 0.423, 0.12, -0.56 + pane * 0.37), Vector3(0.04, 0.19, 0.26), Metal.WINDOW)
	_flush_structure(_tram)
