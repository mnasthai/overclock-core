extends Node3D
## 3D replay presentation. Poses, effects and broadcast graphics share the same film frame.

const Replay := preload("res://m1_replay.gd")
const Timeline := preload("res://m4_timeline.gd")
const ArenaEnv := preload("res://m4_arena_env.gd")
const MechRig := preload("res://m4_mech_rig.gd")
const Pilots := preload("res://m4_pilot_liveries.gd")
const Broadcast := preload("res://m4_broadcast.gd")

const HUD_GOLD := Broadcast.AMBER
const HUD_ALERT := Broadcast.ALERT
const HUD_CYAN := Broadcast.ICE

var replay: Replay
var timeline: Timeline
var env_node: ArenaEnv
var camera: Camera3D
var rigs: Array[MechRig] = []
var hud_layer: CanvasLayer
var hud_ctrl: Broadcast

var fps: int = 30
var pov: int = -1
var intro_frames: int = 0
var stepped_hold: int = 2
var frame: int = -1
var capture_start: int = 0
var capture_end: int = 0

# Pooled 3D dynamic geometry for ribbons, slash arcs, beams, shock rings, and projectiles
var _fx_ribbon_mi: MeshInstance3D
var _fx_ribbon_mesh: ImmediateMesh
var _fx_solid_root: Node3D
var _proj_pool: Array[MeshInstance3D] = []
var _ring_pool: Array[MeshInstance3D] = []
var _sphere_mesh: SphereMesh
var _box_mesh: BoxMesh
var _cyl_mesh: CylinderMesh
var _torus_mesh: TorusMesh
var _proj_mats: Array[StandardMaterial3D] = []
var _ring_mats: Array[StandardMaterial3D] = []

# Pre-indexed recent projectile trajectories for silky 3D ribbons (id -> [{step, pos}])
var _proj_history: Dictionary = {}


func setup(data: Replay, film_fps: int, observer: int, intro := 0, vox_hold := 2,
		shot := "broadcast", subject := -1, start_frame := 0, frame_count := 0) -> void:
	replay = data
	fps = film_fps
	pov = observer
	intro_frames = maxi(0, intro)
	stepped_hold = maxi(1, vox_hold)
	timeline = Timeline.new()
	timeline.setup(replay, fps, intro_frames, stepped_hold, shot, subject)
	capture_start = start_frame
	capture_end = timeline.frames.size()
	if frame_count > 0 and start_frame < capture_end:
		capture_end = start_frame + mini(frame_count, capture_end - start_frame)
	frame = capture_start - 1
	_build_proj_history()


func print_audit() -> void:
	var step_frames := PackedStringArray()
	for f in timeline.step_first_frame:
		step_frames.append(str(f))
	print("AUDIO_TIMELINE %d %s" % [timeline.frames.size(), ",".join(step_frames)])
	var last_step := replay.snapshots.size() - 1
	print("M4_3D_AUDIT frames=%d steps=%d intro=%d vox_hold=%d winner=%d reason=%s" % [
		timeline.frames.size(), last_step + 1, intro_frames, stepped_hold, replay.winner, replay.reason])


func _build_proj_history() -> void:
	_proj_history.clear()
	for snap in replay.snapshots:
		for pid_var in snap.projectiles.keys():
			var pid: int = int(pid_var)
			var p: Replay.Projectile = snap.projectiles[pid]
			if not _proj_history.has(pid):
				_proj_history[pid] = []
			(_proj_history[pid] as Array).append({"step": snap.step, "pos": p.pos / 1000.0})


func _ready() -> void:
	Engine.max_fps = fps
	get_viewport().msaa_3d = Viewport.MSAA_4X

	# 1) Camera3D
	camera = Camera3D.new()
	camera.fov = Timeline.FOV_DEG
	camera.keep_aspect = Camera3D.KEEP_HEIGHT
	camera.near = 0.25
	camera.far = 220.0
	camera.current = true
	add_child(camera)

	# 2) Orbital deck
	env_node = ArenaEnv.new()
	add_child(env_node)
	env_node.build(replay)

	# 3) Chibi Ceramic Mech Figurines
	rigs.clear()
	for seat in range(replay.seat_count):
		var rig := MechRig.new()
		add_child(rig)
		var kit: Replay.Loadout = replay.loadouts[seat] if seat < replay.loadouts.size() else null
		rig.build(seat, kit, Pilots.for_player(replay.player_names[seat]))
		rigs.append(rig)

	# 4) Dynamic 3D VFX & Projectile pools
	_init_fx_pools()

	# 5) Crisp 2D Broadcast HUD Layer on top of 3D world
	hud_layer = CanvasLayer.new()
	hud_layer.layer = 10
	add_child(hud_layer)
	hud_ctrl = Broadcast.new()
	hud_ctrl.setup(replay, timeline, camera)
	hud_layer.add_child(hud_ctrl)
	hud_ctrl.set_anchors_and_offsets_preset(Control.PRESET_FULL_RECT)

	# Render the first selected frame immediately for the initial movie frame.
	_apply_frame(capture_start)


func _init_fx_pools() -> void:
	_fx_ribbon_mesh = ImmediateMesh.new()
	_fx_ribbon_mi = MeshInstance3D.new()
	_fx_ribbon_mi.mesh = _fx_ribbon_mesh
	_fx_ribbon_mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	var rib_mat := StandardMaterial3D.new()
	rib_mat.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
	rib_mat.vertex_color_use_as_albedo = true
	rib_mat.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
	rib_mat.cull_mode = BaseMaterial3D.CULL_DISABLED
	rib_mat.no_depth_test = false
	_fx_ribbon_mi.material_override = rib_mat
	add_child(_fx_ribbon_mi)

	_fx_solid_root = Node3D.new()
	add_child(_fx_solid_root)

	_sphere_mesh = SphereMesh.new()
	_sphere_mesh.radius = 0.5
	_sphere_mesh.height = 1.0
	_sphere_mesh.radial_segments = 14
	_sphere_mesh.rings = 8

	_box_mesh = BoxMesh.new()
	_box_mesh.size = Vector3.ONE

	_cyl_mesh = CylinderMesh.new()
	_cyl_mesh.top_radius = 0.5
	_cyl_mesh.bottom_radius = 0.5
	_cyl_mesh.height = 1.0
	_cyl_mesh.radial_segments = 12

	_torus_mesh = TorusMesh.new()
	_torus_mesh.inner_radius = 0.84
	_torus_mesh.outer_radius = 1.0
	_torus_mesh.rings = 24
	_torus_mesh.ring_segments = 8


func _acquire_proj(idx: int) -> MeshInstance3D:
	while _proj_pool.size() <= idx:
		var mi := MeshInstance3D.new()
		mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		var m := StandardMaterial3D.new()
		m.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		m.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
		mi.material_override = m
		_fx_solid_root.add_child(mi)
		_proj_pool.append(mi)
		_proj_mats.append(m)
	var out := _proj_pool[idx]
	out.visible = true
	out.rotation = Vector3.ZERO
	return out


func _acquire_ring(idx: int) -> MeshInstance3D:
	while _ring_pool.size() <= idx:
		var mi := MeshInstance3D.new()
		mi.mesh = _torus_mesh
		mi.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
		var m := StandardMaterial3D.new()
		m.shading_mode = BaseMaterial3D.SHADING_MODE_UNSHADED
		m.transparency = BaseMaterial3D.TRANSPARENCY_ALPHA
		mi.material_override = m
		_fx_solid_root.add_child(mi)
		_ring_pool.append(mi)
		_ring_mats.append(m)
	var out := _ring_pool[idx]
	out.visible = true
	out.rotation = Vector3.ZERO
	return out


func _process(_delta: float) -> void:
	frame += 1
	if frame >= capture_end:
		set_process(false)
		get_tree().quit()
		return
	_apply_frame(frame)
	if frame == capture_end - 1:
		set_process(false)
		get_tree().quit()


func _apply_frame(f_idx: int) -> void:
	var sample := timeline.frames[clampi(f_idx, 0, timeline.frames.size() - 1)]
	var snap := replay.snapshots[sample.step]
	env_node.update_collapse(sample.gt, snap.wave, timeline.shrink_step_by_wave)

	var poses: Array[Timeline.UnitPose] = []
	for seat in range(replay.seat_count):
		var pose := timeline.eval_pose(seat, f_idx)
		rigs[seat].apply_pose(pose, f_idx)
		poses.append(pose)

	var eye_frame := timeline.first_person_eye_frame(f_idx)
	var first_person := eye_frame >= 0
	if first_person:
		var rig := rigs[timeline.subject]
		var eye_pose := poses[timeline.subject]
		if eye_frame != f_idx:
			eye_pose = timeline.eval_pose(timeline.subject, eye_frame)
			rig.apply_pose(eye_pose, eye_frame)
		var eye := rig.eye_anchor.global_position
		var yaw := eye_pose.yaw
		# Use the replay aim on a level horizon, independent of the animated helmet's roll and recoil.
		var forward := Vector3(-sin(yaw), -0.10, -cos(yaw))
		camera.near = 0.05
		camera.fov = 62.0
		camera.look_at_from_position(eye, eye + forward, Vector3.UP)
		rig.hide()
	else:
		var viewport_size := camera.get_viewport().get_visible_rect().size
		var cam_info := timeline.compute_camera(f_idx, viewport_size.x / maxf(1.0, viewport_size.y))
		camera.near = 0.25
		camera.fov = float(cam_info["fov"])
		camera.look_at_from_position(cam_info["eye"], cam_info["target"], Vector3.UP)

	_update_3d_fx(sample, poses, f_idx)
	hud_ctrl.film_frame = f_idx
	hud_ctrl.first_person_active = first_person
	hud_ctrl.queue_redraw()


func _update_3d_fx(sample: Timeline.FrameSample, poses: Array[Timeline.UnitPose], f_idx: int) -> void:
	_fx_ribbon_mesh.clear_surfaces()
	var p_used := 0
	var r_used := 0

	# Begin ribbon triangle surface
	var tri_verts := PackedVector3Array()
	var tri_cols := PackedColorArray()

	var snap := replay.snapshots[sample.step]
	var next_snap := replay.snapshots[mini(sample.step + 1, replay.snapshots.size() - 1)]

	# A) Air-drop touchdown dust rings during intro
	if sample.is_intro:
		for seat in range(replay.seat_count):
			var dt := sample.gt - timeline._drop_land_gt[seat]
			if dt >= 0.0 and dt < 7.0:
				var u := dt / 7.0
				var ring := _acquire_ring(r_used)
				var mat := _ring_mats[r_used]
				r_used += 1
				var upos := replay.snapshots[0].units[seat].pos / 1000.0
				ring.position = Vector3(upos.x, 0.06, upos.y)
				var rad := lerpf(0.35, 1.95, 1.0 - pow(1.0 - u, 2.2))
				ring.scale = Vector3(rad, 0.25, rad)
				var col := MechRig.seat_color(seat).lerp(Color.WHITE, 0.55)
				mat.albedo_color = Color(col.r, col.g, col.b, (1.0 - u) * 0.85)
				mat.emission_enabled = true
				mat.emission = col
				mat.emission_energy_multiplier = 1.5
		_finalize_fx(p_used, r_used, tri_verts, tri_cols)
		return

	# B) Active 3D Projectiles + Smooth 3D Ribbons
	var linger := 1.0 - smoothstep(0.0, 6.0, sample.gt - (replay.snapshots.size() - 1))
	for pid_var in snap.projectiles.keys():
		if linger <= 0.0:
			break
		var pid: int = int(pid_var)
		var pr: Replay.Projectile = snap.projectiles[pid]
		var pos2 := pr.pos / 1000.0
		if next_snap.projectiles.has(pid):
			pos2 = pos2.lerp(next_snap.projectiles[pid].pos / 1000.0, sample.frac)
		else:
			pos2 += (pr.velocity / 1000.0) * sample.frac

		var col := MechRig.seat_color(pr.owner)
		var y_h := 0.64

		if pr.kind == "PRISM_WALL":
			var end2: Vector2 = replay.prism_ends.get(pid, pr.pos) / 1000.0
			var mid := (pos2 + end2) * 0.5
			var span := pos2.distance_to(end2)
			var wall_mi := _acquire_proj(p_used)
			var wall_mat := _proj_mats[p_used]
			p_used += 1
			wall_mi.mesh = _box_mesh
			wall_mi.position = Vector3(mid.x, 0.72, mid.y)
			var ang := atan2(-(end2.x - pos2.x), -(end2.y - pos2.y))
			wall_mi.rotation = Vector3(0.0, ang, 0.0)
			wall_mi.scale = Vector3(0.14, 1.38, maxf(0.2, span))
			wall_mat.albedo_color = Color(0.28, 0.92, 1.0, 0.52)
			wall_mat.emission_enabled = true
			wall_mat.emission = Color("#58ECFF")
			wall_mat.emission_energy_multiplier = 2.0
			continue

		if pr.kind == "PHASE_ANCHOR":
			var ring := _acquire_ring(r_used)
			var rmat := _ring_mats[r_used]
			r_used += 1
			ring.position = Vector3(pos2.x, 0.08, pos2.y)
			ring.scale = Vector3(0.68, 0.35, 0.68)
			rmat.albedo_color = Color(col.r, col.g, col.b, 0.88)
			rmat.emission_enabled = true
			rmat.emission = col
			rmat.emission_energy_multiplier = 2.2
			var core := _acquire_proj(p_used)
			var cmat := _proj_mats[p_used]
			p_used += 1
			core.mesh = _box_mesh
			core.position = Vector3(pos2.x, 0.55 + 0.08 * sin(sample.gt * 0.9), pos2.y)
			core.rotation = Vector3(0.7, sample.gt * 0.35, 0.7)
			core.scale = Vector3.ONE * 0.28
			cmat.albedo_color = Color("#C8F8FF")
			cmat.emission_enabled = true
			cmat.emission = col
			cmat.emission_energy_multiplier = 2.6
			continue

		if pr.kind == "GRAV_WELL":
			var well := _acquire_proj(p_used)
			var wmat := _proj_mats[p_used]
			p_used += 1
			well.mesh = _sphere_mesh
			well.position = Vector3(pos2.x, 0.68, pos2.y)
			var pulse := 1.0 + 0.07 * sin(sample.gt * 0.8)
			well.scale = Vector3.ONE * (0.56 * pulse)
			wmat.albedo_color = Color("#30224c")
			wmat.emission_enabled = false
			var gring := _acquire_ring(r_used)
			var grmat := _ring_mats[r_used]
			r_used += 1
			gring.position = well.position
			gring.rotation = Vector3(0.55, sample.gt * 0.08, -0.18)
			gring.scale = Vector3(0.48, 0.17, 0.48)
			grmat.albedo_color = Color("#ece1ff")
			grmat.emission_enabled = true
			grmat.emission = Color("#bb92f5")
			grmat.emission_energy_multiplier = 0.6
			for arm in range(3):
				var curve: Array[Vector3] = []
				for j in range(12):
					var t := j / 11.0
					var angle := arm * TAU / 3.0 + sample.gt * 0.095 + t * 1.5
					var rad := (1.6 - t * 1.18) * pulse
					curve.append(Vector3(pos2.x + cos(angle) * rad, 0.16 + 0.36 * t, pos2.y + sin(angle) * rad))
				_append_ribbon(tri_verts, tri_cols, curve, 0.085, Color("#c39bfa"), 0.93)
			continue

		# Standard moving / hovering projectiles (2.5x bolder, blazing white core + thick neon trail!)
		var mi := _acquire_proj(p_used)
		var mat := _proj_mats[p_used]
		p_used += 1
		var rad := clampf(float(pr.radius) / 1000.0 * 2.55, 0.28, 0.72)
		var dir2 := pr.velocity.normalized() if pr.velocity.length_squared() > 1.0 else Vector2.RIGHT
		var yaw := atan2(-dir2.x, -dir2.y)
		mi.position = Vector3(pos2.x, y_h, pos2.y)
		mi.rotation = Vector3(0.0, yaw, 0.0)

		var pcol := col.lightened(0.22)
		var trail_w := 0.24
		match pr.kind:
			"BAZOOKA":
				mi.mesh = _sphere_mesh
				mi.scale = Vector3(rad * 1.35, rad * 1.35, rad * 2.45)
				pcol = HUD_GOLD
				trail_w = 0.42
			"MISSILE":
				mi.mesh = _sphere_mesh
				mi.scale = Vector3(rad * 1.15, rad * 1.15, rad * 2.65)
				pcol = Color("#FF6A28")
				trail_w = 0.34
			"SHOTGUN_PELLET":
				mi.mesh = _sphere_mesh
				mi.scale = Vector3(maxf(0.24, rad * 1.1), maxf(0.24, rad * 1.1), maxf(0.45, rad * 2.0))
				pcol = Color("#FFD454")
				trail_w = 0.20
			"PROX_MINE":
				mi.mesh = _sphere_mesh
				mi.position.y = 0.28
				mi.scale = Vector3(0.50, 0.30, 0.50)
				pcol = HUD_ALERT if ((f_idx / 4) % 2 == 0) else Color("#505C74")
			"RECON_BEACON", "RETURN_BEACON":
				mi.mesh = _box_mesh
				mi.position.y = 0.38
				mi.rotation = Vector3(0, sample.gt * 0.08, 0)
				mi.scale = Vector3(0.30, 0.60, 0.30)
				pcol = HUD_GOLD if pr.kind == "RECON_BEACON" else col
			"DRONE_POD":
				mi.mesh = _box_mesh
				mi.position.y = 1.12 + 0.10 * sin(sample.gt * 0.9 + float(pid))
				mi.rotation = Vector3(0.0, sample.gt * 0.45, 0.0)
				mi.scale = Vector3(0.46, 0.28, 0.46)
				pcol = col
			_:
				# PULSE_RIFLE: blazing elongated plasma tracer bolt!
				mi.mesh = _sphere_mesh
				mi.scale = Vector3(rad * 0.92, rad * 0.92, rad * 3.40)
				pcol = col.lightened(0.28)
				trail_w = 0.25

		mat.albedo_color = pcol.lightened(0.45)
		mat.emission_enabled = true
		mat.emission = pcol
		mat.emission_energy_multiplier = 3.8

		# Dual-layer 3D glowing ribbon trail (vivid outer aura + blinding white-hot inner core!)
		if pr.velocity.length_squared() > 2500.0:
			var pts: Array[Vector3] = [Vector3(pos2.x, y_h, pos2.y)]
			var hist: Array = _proj_history.get(pid, [])
			var taken := 0
			for hi in range(hist.size() - 1, -1, -1):
				var rec: Dictionary = hist[hi]
				if int(rec["step"]) <= sample.step:
					var hp: Vector2 = rec["pos"]
					if hp.distance_to(pos2) > 0.08 or taken > 0:
						pts.append(Vector3(hp.x, y_h, hp.y))
						taken += 1
						if taken >= 7:
							break
			if pts.size() < 2:
				var back := pos2 - dir2 * 1.45
				pts.append(Vector3(back.x, y_h, back.y))
			_append_ribbon(tri_verts, tri_cols, pts, trail_w * 1.05, pcol.darkened(0.45), 0.94)
			_append_ribbon(tri_verts, tri_cols, pts, trail_w * 0.70, pcol, 0.94)
			_append_ribbon(tri_verts, tri_cols, pts, trail_w * 0.23, Color("#fff5db"), 0.98)
			var side := Vector3(-dir2.y, 0.0, dir2.x)
			var along := Vector3(dir2.x, 0.0, dir2.y)
			if pr.flags & 64: # EMP_SLOW
				var arc: Array[Vector3] = []
				for n in range(5):
					var kink := sin(float(pid + n * 3) + floorf(sample.gt) * 1.7) * 0.21
					arc.append(pts[0] - along * n * 0.23 + side * (0.24 + kink) + Vector3.UP * 0.12)
				_append_ribbon(tri_verts, tri_cols, arc, 0.056, Color("#c4faff"), 1.0)
			if pr.flags & 8: # JAMMER
				for n in range(2):
					var dash := pts[0] - along * (0.35 + 0.55 * n) - side * 0.26
					_append_beam_quad(tri_verts, tri_cols, dash, dash - along * 0.32, 0.046, Color("#ef91e2"), 0.95)

	# Let the final recorded projectiles dissolve before the winner close-up.
	if linger < 1.0 and linger > 0.0:
		for j in range(p_used):
			_proj_mats[j].albedo_color.a *= linger
			_proj_pool[j].scale *= lerpf(0.45, 1.0, linger)
		for j in range(r_used):
			_ring_mats[j].albedo_color.a *= linger
		for j in range(tri_cols.size()):
			var c := tri_cols[j]
			c.a *= linger
			tri_cols[j] = c

	# C) Unit Melee 3D Slash Arcs, Pile Bunker Kill-Lines, CAST_LOCK Rail Lasers & QB Afterimage Ribbons
	for seat in range(replay.seat_count):
		var u := snap.units[seat]
		var pose := poses[seat]
		if not pose.visible or not u.alive or sample.is_outro:
			continue
		var col := MechRig.seat_color(seat)
		var kit: Replay.Loadout = replay.loadouts[seat] if seat < replay.loadouts.size() else null
		var fwd := Vector3(-sin(pose.yaw), 0.0, -cos(pose.yaw))
		var base_p := Vector3(pose.pos.x, 0.78, pose.pos.z)

		# QB explosive dual-core speed ribbon + holographic dash afterimages!
		if u.mode == "QB":
			var qpts: Array[Vector3] = [base_p]
			for lag in range(1, 6):
				var ps := replay.snapshots[maxi(0, sample.step - lag)].units[seat]
				if ps.alive:
					var qp := Vector3(ps.pos.x / 1000.0, 0.72, ps.pos.y / 1000.0)
					qpts.append(qp)
					if lag <= 2:
						var gh := _acquire_proj(p_used)
						var gmat := _proj_mats[p_used]
						p_used += 1
						gh.mesh = _sphere_mesh
						gh.position = qp
						gh.scale = Vector3(0.72, 1.15, 0.72) * (1.0 - float(lag) * 0.22)
						gmat.albedo_color = Color(col.r, col.g, col.b, 0.44 - float(lag) * 0.14)
						gmat.emission_enabled = true
						gmat.emission = col
						gmat.emission_energy_multiplier = 2.6
			_append_ribbon(tri_verts, tri_cols, qpts, 0.46, col.lightened(0.25), 0.84)
			_append_ribbon(tri_verts, tri_cols, qpts, 0.18, Color.WHITE, 0.92)

		# CAST_LOCK blinding crimson Railgun sniper telegraph + pulsing energy core!
		if u.mode == "CAST_LOCK" and kit != null and kit.slots.has("RAIL_BEAM"):
			var ch := clampf(float(u.ph) / 4.0, 0.25, 1.0)
			_append_beam_quad(tri_verts, tri_cols, base_p + fwd * 0.45, base_p + fwd * 16.0, 0.08 + 0.08 * ch, HUD_ALERT, 0.60 + 0.40 * ch)
			_append_beam_quad(tri_verts, tri_cols, base_p + fwd * 0.45, base_p + fwd * 16.0, 0.03 + 0.03 * ch, Color.WHITE, 0.85 * ch)

		# MELEE huge ultra-bright 3D slash arc / Pile Bunker execution beam!
		if u.mode == "MELEE":
			var melee_id := kit.melee_id if kit != null else "PULSE_BLADE"
			if melee_id == "PILE_BUNKER":
				if pose.melee_charge > 0.0:
					_append_beam_quad(tri_verts, tri_cols, base_p + fwd * 0.35, base_p + fwd * 2.15,
						0.09 + 0.09 * pose.melee_charge, HUD_ALERT, 0.55 + 0.45 * pose.melee_charge)
					_append_beam_quad(tri_verts, tri_cols, base_p + fwd * 0.35, base_p + fwd * 2.15,
						0.035, Color.WHITE, 0.90 * pose.melee_charge)
				elif pose.melee_active:
					_append_beam_quad(tri_verts, tri_cols, base_p + fwd * 0.20, base_p + fwd * 2.85,
						0.56 * pose.melee_swing, HUD_GOLD, 0.96 * pose.melee_swing)
					_append_beam_quad(tri_verts, tri_cols, base_p + fwd * 0.20, base_p + fwd * 3.05,
						0.24 * pose.melee_swing, Color.WHITE, 1.0 * pose.melee_swing)
			else:
				var reach := 2.75 if melee_id == "LASER_WHIP" else 1.98
				var half_arc := PI * 5.0 / 12.0 if melee_id == "LASER_WHIP" else PI / 3.0
				if pose.melee_charge > 0.0:
					_append_slash_arc(tri_verts, tri_cols, Vector3(pose.pos.x, 0.10, pose.pos.z), pose.yaw,
						reach - 0.22, reach, half_arc, col, 0.35 + 0.35 * pose.melee_charge)
				elif pose.melee_active:
					var al := pose.melee_swing
					_append_slash_arc(tri_verts, tri_cols, base_p, pose.yaw, reach * 0.36, reach * 1.05, half_arc, col, 0.88 * al)
					_append_slash_arc(tri_verts, tri_cols, base_p + Vector3(0.0, 0.05, 0.0), pose.yaw,
						reach * 0.72, reach * 1.08, half_arc, Color.WHITE, 0.98 * al)

	# D) Recent Replay Event 3D VFX (Muzzle Flashes, Rail Beams + Rings, Hits, Sparks, Stagger, Direct, KO)
	var lo_s := maxi(0, sample.step - 7)
	var hi_s := mini(replay.snapshots.size() - 1, sample.step)
	for s_i in range(lo_s, hi_s + 1):
		var age := sample.gt - float(s_i)
		if age < 0.0 or age > 7.5:
			continue
		for ev in replay.snapshots[s_i].events:
			var ep := ev.pos / 1000.0
			var epos := Vector3(ep.x, 0.78, ep.y)
			if ev.code == 1 and age < 2.2:
				var mf_u := 1.0 - age / 2.2
				var col := MechRig.seat_color(ev.actor)
				var size := 0.95 if ev.source in ["BAZOOKA", "RAIL_BEAM"] else 0.53
				_impact_flare(tri_verts, tri_cols, epos, size * mf_u, col, mf_u, 0.25 + 0.18 * (ev.entity_id % 3))
			elif ev.code == 13 and ev.source == "RAIL_BEAM" and age < 5.5:
				var actor_p := replay.snapshots[s_i].units[ev.actor].pos / 1000.0
				var start_v := Vector3(actor_p.x, 0.82, actor_p.y)
				var fade := 1.0 - age / 5.5
				var col := MechRig.seat_color(ev.actor)
				_append_beam_quad(tri_verts, tri_cols, start_v, epos, 0.37 * fade, col.darkened(0.38), 0.90 * fade)
				_append_beam_quad(tri_verts, tri_cols, start_v, epos, 0.27 * fade, col, 0.96 * fade)
				_append_beam_quad(tri_verts, tri_cols, start_v + Vector3.UP * 0.04, epos + Vector3.UP * 0.04, 0.11 * fade, Color.WHITE, fade)
				var axis := epos - start_v
				for ri in range(1, 5):
					var rr := _acquire_ring(r_used)
					var rrmat := _ring_mats[r_used]
					r_used += 1
					rr.position = start_v.lerp(epos, float(ri) * 0.22)
					rr.rotation = Vector3(PI * 0.5, atan2(axis.x, axis.z), 0.0)
					var rad_b := lerpf(0.24, 0.84, 1.0 - fade)
					rr.scale = Vector3(rad_b, 0.22, rad_b)
					rrmat.albedo_color = Color(col.r, col.g, col.b, fade * 0.85)
					rrmat.emission_enabled = true
					rrmat.emission = col.lerp(Color.WHITE, 0.4)
					rrmat.emission_energy_multiplier = 3.2
			elif ev.code == 10 and age < 6.0:
				# Vertical slivers follow the exit, staying clear of the falling rig.
				var fall_t := age / 6.0
				for strip in range(5):
					var angle := TAU * strip / 5.0 + 0.37
					var foot := Vector3(ep.x + cos(angle) * 0.73, 0.8 - 2.4 * fall_t * fall_t, ep.y + sin(angle) * 0.73)
					_ink_shard(tri_verts, tri_cols, foot, foot - Vector3.UP * (0.6 + 0.45 * fall_t), 0.041, Color("#b6d5ed"), 1.0 - fall_t)
			elif ev.code in [3, 4, 5, 6, 7, 8, 11] and age < 6.5:
				var max_age := 6.5 if ev.code in [7, 8, 11] else 4.2
				if age > max_age:
					continue
				var u := age / max_age
				var ring := _acquire_ring(r_used)
				var rmat := _ring_mats[r_used]
				r_used += 1
				var max_r := 1.45
				var rcol := HUD_GOLD
				var spark_n := 5
				match ev.code:
					3:
						max_r = 1.65 if ev.damage >= 15 else 1.05
						rcol = HUD_GOLD if ev.damage >= 15 else Color("#FFEE99")
						spark_n = 7 if ev.damage >= 15 else 4
					4:
						max_r = 0.95
						rcol = Color("#D6EBFF")
						spark_n = 5
					5:
						max_r = 1.40
						rcol = HUD_CYAN
						spark_n = 4
					6:
						max_r = 2.40
						rcol = HUD_CYAN
						spark_n = 8
					7:
						max_r = 3.20
						rcol = HUD_ALERT
						spark_n = 10
					8:
						max_r = 3.80
						rcol = HUD_GOLD
						spark_n = 12
					11:
						max_r = 4.20
						rcol = HUD_ALERT
						spark_n = 12
				var rad := lerpf(0.28, max_r, 1.0 - pow(1.0 - u, 2.4))
				ring.position = Vector3(ep.x, 0.72 if ev.code in [3, 4, 5] else 0.24, ep.y)
				ring.scale = Vector3(rad, 0.36, rad)
				rmat.albedo_color = Color(rcol.r, rcol.g, rcol.b, (1.0 - u) * 0.96)
				rmat.emission_enabled = true
				rmat.emission = rcol
				rmat.emission_energy_multiplier = 3.4

				# Tapered cel splinters each have a shadow face and a hot edge.
				for sk in range(spark_n):
					var ang := float(sk) * TAU / float(spark_n) + float(s_i * 7 + ev.code) * 0.43
					var spd_k := max_r * (0.72 + 0.35 * sin(float(sk * 13 + s_i)))
					var d_vec := Vector3(cos(ang), 0.35 + 0.25 * cos(float(sk * 5)), sin(ang))
					var p0 := epos + d_vec * (spd_k * u * 0.55)
					var p1 := epos + d_vec * (spd_k * minf(1.15, u * 0.95 + 0.16))
					_ink_shard(tri_verts, tri_cols, p0, p1, (0.10 if ev.code in [6,7,8,11] else 0.06) * (1.0 - u), rcol, 1.0 - u)

				if age < 2.6:
					var flash_u := 1.0 - age / 2.6
					var size := (1.65 if ev.code in [7,8,11] else 0.62) * flash_u
					_impact_flare(tri_verts, tri_cols, epos + Vector3.UP * 0.18, size, rcol, flash_u, -0.28)

	_finalize_fx(p_used, r_used, tri_verts, tri_cols)


func _ink_shard(verts: PackedVector3Array, cols: PackedColorArray, start: Vector3, tip: Vector3, width: float, tint: Color, opacity: float) -> void:
	var side := (tip - start).cross(camera.global_basis.z).normalized() * width
	var shoulder := start.lerp(tip, 0.25)
	var keel := shoulder + side * 0.12
	verts.append_array(PackedVector3Array([start, shoulder - side, tip, start, tip, keel, keel, tip, shoulder + side, keel, shoulder + side, start]))
	for col: Color in [tint.darkened(0.32), tint.darkened(0.32), tint.lerp(Color.WHITE, 0.76), tint]:
		for _corner in range(3):
			cols.append(Color(col, opacity))


func _impact_flare(verts: PackedVector3Array, cols: PackedColorArray, center: Vector3, radius: float, tint: Color, opacity: float, tilt: float) -> void:
	# A screen-facing ink silhouette, colour plate and paper core, all pinned to the 3D contact.
	var right := camera.global_basis.x
	var up := camera.global_basis.y
	var forward := camera.global_basis.z
	var shapes := [1.27, 0.50, 0.87, 0.39, 1.06, 0.48, 0.72, 0.42]
	for layer in range(3):
		var scale_factor: float = [1.0, 0.84, 0.53][layer]
		var color: Color = [Color("#29213d"), tint, Color("#fff8df")][layer]
		var origin := center + forward * (0.012 * layer)
		for i in range(8):
			var angle := tilt + i * PI * 0.25
			var axis := right * cos(angle) + up * sin(angle)
			var side := (up * cos(angle) - right * sin(angle)) * (0.145 * radius * scale_factor)
			var r := radius * scale_factor
			var tip := origin + axis * (float(shapes[i]) * r)
			var base := origin + axis * (0.08 * r)
			verts.append_array(PackedVector3Array([base-side, tip, base+side, base-side, base+side, origin]))
			for _corner in range(6):
				cols.append(Color(color, opacity))


func _finalize_fx(p_used: int, r_used: int, tri_verts: PackedVector3Array, tri_cols: PackedColorArray) -> void:
	for i in range(p_used, _proj_pool.size()):
		_proj_pool[i].visible = false
	for i in range(r_used, _ring_pool.size()):
		_ring_pool[i].visible = false

	if tri_verts.size() >= 3:
		_fx_ribbon_mesh.surface_begin(Mesh.PRIMITIVE_TRIANGLES)
		for i in range(tri_verts.size()):
			_fx_ribbon_mesh.surface_set_color(tri_cols[i])
			_fx_ribbon_mesh.surface_add_vertex(tri_verts[i])
		_fx_ribbon_mesh.surface_end()


func _append_ribbon(verts: PackedVector3Array, cols: PackedColorArray, pts: Array[Vector3], half_w: float, col: Color, alpha: float) -> void:
	if pts.size() < 2:
		return
	var n := pts.size()
	for i in range(n - 1):
		var a := pts[i]
		var b := pts[i + 1]
		var d := b - a
		d.y = 0.0
		if d.length_squared() < 1e-6:
			continue
		var perp := Vector3(-d.z, 0.0, d.x).normalized()
		var t0 := float(i) / float(n - 1)
		var t1 := float(i + 1) / float(n - 1)
		var w0 := half_w * (1.0 - t0 * 0.72)
		var w1 := half_w * (1.0 - t1 * 0.72)
		var c0 := Color(col.r, col.g, col.b, alpha * (1.0 - t0))
		var c1 := Color(col.r, col.g, col.b, alpha * (1.0 - t1))
		var aL := a - perp * w0
		var aR := a + perp * w0
		var bL := b - perp * w1
		var bR := b + perp * w1
		verts.append(aL); cols.append(c0)
		verts.append(aR); cols.append(c0)
		verts.append(bR); cols.append(c1)
		verts.append(aL); cols.append(c0)
		verts.append(bR); cols.append(c1)
		verts.append(bL); cols.append(c1)


func _append_beam_quad(verts: PackedVector3Array, cols: PackedColorArray, a: Vector3, b: Vector3, half_w: float, col: Color, alpha: float) -> void:
	var d := b - a
	d.y = 0.0
	if d.length_squared() < 1e-6:
		return
	var perp := Vector3(-d.z, 0.0, d.x).normalized() * half_w
	var c := Color(col.r, col.g, col.b, alpha)
	var aL := a - perp
	var aR := a + perp
	var bL := b - perp
	var bR := b + perp
	verts.append(aL); cols.append(c)
	verts.append(aR); cols.append(c)
	verts.append(bR); cols.append(c)
	verts.append(aL); cols.append(c)
	verts.append(bR); cols.append(c)
	verts.append(bL); cols.append(c)


func _append_slash_arc(verts: PackedVector3Array, cols: PackedColorArray, center: Vector3, yaw: float,
		r_in: float, r_out: float, half_arc: float, col: Color, alpha: float) -> void:
	var segs := 18
	for i in range(segs):
		var u0 := float(i) / float(segs)
		var u1 := float(i + 1) / float(segs)
		var a0 := yaw + lerpf(-half_arc, half_arc, u0)
		var a1 := yaw + lerpf(-half_arc, half_arc, u1)
		var d0 := Vector3(-sin(a0), 0.0, -cos(a0))
		var d1 := Vector3(-sin(a1), 0.0, -cos(a1))
		var edge0 := sin(PI * u0)
		var edge1 := sin(PI * u1)
		var c0 := Color(col.r, col.g, col.b, alpha * edge0)
		var c1 := Color(col.r, col.g, col.b, alpha * edge1)
		var i0 := center + d0 * r_in
		var o0 := center + d0 * r_out
		var i1 := center + d1 * r_in
		var o1 := center + d1 * r_out
		verts.append(i0); cols.append(c0)
		verts.append(o0); cols.append(c0)
		verts.append(o1); cols.append(c1)
		verts.append(i0); cols.append(c0)
		verts.append(o1); cols.append(c1)
		verts.append(i1); cols.append(c1)


