extends RefCounted
## Deterministic cinematic timeline, camera planner, and replay-lookahead pose evaluator
## for the M4 Light-3D ("素体小人 × 赛博机甲") renderer.
## Every frame is a pure function of frame index and replay data — zero _delta drift, zero RNG.

const Replay := preload("res://m1_replay.gd")

const STEP_RATE := 20.0
const INTRO_STEPS := 28.0
const OUTRO_SECONDS := 1.85
const FOV_DEG := 38.0
const ARENA_YAW := -12.0
const TRACK_RADIUS := 9  # Replay steps on either side of the camera's operating point.
const HOLD_FRAMES := {6: 2, 7: 3, 8: 4}
const FALL_GRAVITY := 22.0
const FIRST_PERSON := "first-person"
const DEFEAT_POV_SECONDS := 0.40
const SUBJECT_SHOTS := ["follow", FIRST_PERSON]
const SHOTS := ["broadcast", "tactical", "duel", "follow", FIRST_PERSON]

class FrameSample:
	var gt: float
	var step: int
	var frac: float
	var slow_factor: float
	var is_hold: bool
	var hold_code: int
	var is_intro: bool
	var is_outro: bool
	var shake: float

class UnitPose:
	var visible: bool = true
	var pos: Vector3 = Vector3.ZERO
	var yaw: float = 0.0
	var lean: float = 0.0
	var roll: float = 0.0
	var twist: float = 0.0
	var scale_vec: Vector3 = Vector3.ONE
	var hop: float = 0.0
	var head_pitch: float = 0.0
	var head_yaw: float = 0.0
	var arm_r_pitch: float = 0.0
	var arm_r_yaw: float = 0.0
	var arm_l_pitch: float = 0.0
	var arm_l_yaw: float = 0.0
	var leg_l_pitch: float = 0.0
	var leg_r_pitch: float = 0.0
	var flash: float = 0.0
	var booster_power: float = 0.2
	var booster_burst: bool = false
	var melee_charge: float = 0.0
	var melee_swing: float = 0.0
	var melee_active: bool = false
	var guard_alpha: float = 0.0
	var staggered: bool = false
	var slowed: bool = false
	var qb_iframe: bool = false
	var cast_charge: float = 0.0
	var expression: int = 0  # 0=normal, 1=intense, 2=stagger/ko, 3=happy
	var falling: bool = false
	var fallen_t: float = 0.0
	var ko_t: float = -1.0
	var pod_recoil: float = 0.0

var replay: Replay
var fps: int = 30
var intro_frames: int = 0
var stepped_hold: int = 2
var shot: String = "broadcast"
var subject: int = -1
var frames: Array[FrameSample] = []
var step_first_frame := PackedInt32Array()
var shrink_step_by_wave := {}
var shrink_frame_by_wave := {}

# Pre-indexed per-seat replay intelligence for lookahead anticipation
var _fire_steps: Array = []       # seat -> PackedInt32Array
var _qb_steps: Array = []         # seat -> PackedInt32Array
var _hit_steps: Array = []        # seat -> PackedInt32Array
var _death_step: PackedInt32Array = PackedInt32Array()
var _death_code: PackedInt32Array = PackedInt32Array()  # 10=FALL, 11=DEAD
var _death_pos: Array[Vector2] = []
var _drop_land_gt: PackedFloat32Array = PackedFloat32Array()
var _field_w_m: float = 24.0
var _field_h_m: float = 16.0
var _last_step: int = 0
var _victory_yaw_deg: float = 0.0
var _shot_track: Array[Rect2] = []
var _wave_bounds: Dictionary = {}
var _final_impact := false
var _final_fall := false
var _alternate_yaw := ARENA_YAW


static func _clampf(v: float, lo: float, hi: float) -> float:
	return lo if v < lo else (hi if v > hi else v)


static func _ease(t: float) -> float:
	var c := _clampf(t, 0.0, 1.0)
	return c * c * (3.0 - 2.0 * c)


static func _eout(t: float) -> float:
	var c := _clampf(t, 0.0, 1.0)
	return 1.0 - pow(1.0 - c, 3.0)


static func _bump(t: float) -> float:
	return sin(PI * _clampf(t, 0.0, 1.0))


static func _angle_lerp(a: float, b: float, w: float) -> float:
	var diff := fmod(b - a + PI, TAU)
	if diff < 0.0:
		diff += TAU
	diff -= PI
	return a + diff * w


static func _aim_to_yaw(aim: Vector2) -> float:
	if aim.length_squared() < 1e-6:
		return 0.0
	return atan2(-aim.x, -aim.y)


func setup(data: Replay, film_fps: int, intro_count := 0, vox_hold := 2, camera_shot := "broadcast", camera_subject := -1) -> void:
	replay = data
	fps = maxi(20, film_fps)
	intro_frames = maxi(0, intro_count)
	stepped_hold = maxi(1, vox_hold)
	shot = camera_shot
	subject = camera_subject
	_field_w_m = float(replay.cfg.W) / 1000.0
	_field_h_m = float(replay.cfg.H) / 1000.0
	_last_step = maxi(0, replay.snapshots.size() - 1)
	_index_events()
	_plan_camera_track()
	_plan_alternate_yaw()
	_build_timeline()


func _index_events() -> void:
	_fire_steps.clear()
	_qb_steps.clear()
	_hit_steps.clear()
	_death_step.resize(replay.seat_count)
	_death_code.resize(replay.seat_count)
	_death_pos.resize(replay.seat_count)
	_drop_land_gt.resize(replay.seat_count)
	shrink_step_by_wave.clear()
	shrink_frame_by_wave.clear()

	for seat in range(replay.seat_count):
		_fire_steps.append(PackedInt32Array())
		_qb_steps.append(PackedInt32Array())
		_hit_steps.append(PackedInt32Array())
		_death_step[seat] = -1
		_death_code[seat] = 0
		_death_pos[seat] = replay.snapshots[0].units[seat].pos
		# Staggered drop-in landings during intro (-28..0 steps)
		var gap := 3.6 if replay.seat_count <= 2 else 2.6
		_drop_land_gt[seat] = -INTRO_STEPS + 9.0 + float(seat) * gap

	for snap in replay.snapshots:
		for ev in snap.events:
			if ev.code == 1 and ev.actor >= 0 and ev.actor < replay.seat_count:
				(_fire_steps[ev.actor] as PackedInt32Array).append(snap.step)
			elif ev.code == 2 and ev.actor >= 0 and ev.actor < replay.seat_count:
				(_qb_steps[ev.actor] as PackedInt32Array).append(snap.step)
			elif ev.code in [3, 6, 7, 8] and ev.target >= 0 and ev.target < replay.seat_count:
				(_hit_steps[ev.target] as PackedInt32Array).append(snap.step)
			elif ev.code in [10, 11] and ev.target >= 0 and ev.target < replay.seat_count:
				if _death_step[ev.target] < 0:
					_death_step[ev.target] = snap.step
					_death_code[ev.target] = ev.code
					_death_pos[ev.target] = ev.pos
			elif ev.code == 12:
				shrink_step_by_wave[ev.aux] = snap.step


func _build_timeline() -> void:
	frames.clear()
	step_first_frame.resize(replay.snapshots.size())
	for i in range(step_first_frame.size()):
		step_first_frame[i] = -1

	# Hitstop and slow motion belong to the film clock. The camera composes the
	# fighters independently, so successive impacts never switch the shot.
	var drama_windows: Array[Vector4] = []  # start, peak, end, minimum speed
	for snap in replay.snapshots:
		var is_final := snap.step == _last_step
		for ev in snap.events:
			if ev.code == 8:
				drama_windows.append(Vector4(snap.step - (2.2 if is_final else 1.0),
					snap.step, snap.step + (5.2 if is_final else 2.6), 0.30 if is_final else 0.52))
			elif is_final and ev.code in [10, 11]:
				drama_windows.append(Vector4(snap.step - 2.2, snap.step, snap.step + 4.5, 0.32))

	# 1) Intro frames (air-drop landing sequence, gt in [-INTRO_STEPS, 0))
	if intro_frames > 0:
		for k in range(intro_frames):
			var u := float(k) / float(maxi(1, intro_frames))
			var sample := FrameSample.new()
			sample.gt = lerpf(-INTRO_STEPS, -0.001, u)
			sample.step = 0
			sample.frac = 0.0
			sample.slow_factor = 1.0
			sample.is_hold = false
			sample.hold_code = 0
			sample.is_intro = true
			sample.is_outro = false
			# Subtle landing thump shake when each mech touches down
			var land_shake := 0.0
			for seat in range(replay.seat_count):
				var dt := sample.gt - _drop_land_gt[seat]
				if dt >= 0.0 and dt < 2.2:
					land_shake = maxf(land_shake, (1.0 - dt / 2.2) * 0.14)
			sample.shake = land_shake
			frames.append(sample)

	# 2) Combat timeline with hitstop holds and smooth 0.3x slow-mo
	var base_step_per_frame := STEP_RATE / float(fps)
	var gt := 0.0
	var max_gt := float(_last_step)
	var held_steps := {}
	var safety := 0
	while gt <= max_gt + 1e-4 and safety < 24000:
		safety += 1
		var step_i := clampi(int(floorf(gt + 1e-5)), 0, _last_step)
		if step_first_frame[step_i] < 0:
			step_first_frame[step_i] = frames.size()
			var snap_i := replay.snapshots[step_i]
			for ev in snap_i.events:
				if ev.code == 12 and not shrink_frame_by_wave.has(ev.aux):
					shrink_frame_by_wave[ev.aux] = frames.size()

		# Compute active slow motion at this replay instant.
		var slow := 1.0
		for window in drama_windows:
			if gt >= window.x and gt <= window.z:
				var w := 0.0
				if gt < window.y:
					w = _ease((gt - window.x) / (window.y - window.x))
				else:
					w = 1.0 - _ease((gt - window.y) / (window.z - window.y))
				slow = minf(slow, lerpf(1.0, window.w, w))

		var snap := replay.snapshots[step_i]
		var shake := _step_shake(gt, step_i)

		# Check hitstop trigger on first arrival at a major event step
		var hold_cnt := 0
		var hold_code := 0
		if not held_steps.has(step_i):
			for ev in snap.events:
				var hc := int(HOLD_FRAMES.get(ev.code, 0))
				if ev.code == 7:
					hc = 2  # Crisp stagger beat without bogging down tempo
				if step_i == _last_step and ev.code in [8, 11]:
					hc = maxi(hc, 5)
				if hc > hold_cnt:
					hold_cnt = hc
					hold_code = ev.code
			if hold_cnt > 0:
				held_steps[step_i] = true
				for h in range(hold_cnt):
					var hs := FrameSample.new()
					hs.gt = float(step_i)
					hs.step = step_i
					hs.frac = 0.0
					hs.slow_factor = 0.0
					hs.is_hold = true
					hs.hold_code = hold_code
					hs.is_intro = false
					hs.is_outro = false
					hs.shake = maxf(shake, 0.56 if hold_code == 8 else 0.36)
					frames.append(hs)

		var sample := FrameSample.new()
		sample.gt = minf(gt, max_gt)
		sample.step = step_i
		sample.frac = clampf(sample.gt - float(step_i), 0.0, 1.0)
		sample.slow_factor = slow
		sample.is_hold = false
		sample.hold_code = 0
		sample.is_intro = false
		sample.is_outro = false
		sample.shake = shake
		frames.append(sample)

		if gt >= max_gt - 1e-4:
			break
		var next_gt := gt + base_step_per_frame * slow
		# Never skip past a step with hitstop events without landing on it
		var cur_floor := int(floorf(gt + 1e-5))
		var nxt_floor := int(floorf(next_gt + 1e-5))
		if nxt_floor > cur_floor + 1:
			for s in range(cur_floor + 1, mini(nxt_floor, _last_step) + 1):
				if _has_hold_event(s) and not held_steps.has(s):
					next_gt = float(s)
					break
		gt = minf(next_gt, max_gt)

	# Ensure every step index has a valid first_frame
	var last_valid := frames.size() - 1
	for i in range(step_first_frame.size() - 1, -1, -1):
		if step_first_frame[i] < 0:
			step_first_frame[i] = last_valid
		else:
			last_valid = step_first_frame[i]

	# 3) Victory outro frames (gt continues past _last_step for winner sweep & celebration)
	var outro_frames := ceili(float(fps) * OUTRO_SECONDS)
	for k in range(outro_frames):
		var sample := FrameSample.new()
		sample.gt = max_gt + float(k + 1) * base_step_per_frame
		sample.step = _last_step
		sample.frac = 0.0
		sample.slow_factor = 1.0
		sample.is_hold = false
		sample.hold_code = 0
		sample.is_intro = false
		sample.is_outro = true
		sample.shake = 0.0
		frames.append(sample)


func _plan_camera_track() -> void:
	_shot_track.clear()
	_wave_bounds.clear()
	_final_impact = false
	_final_fall = false
	for ev in replay.snapshots[_last_step].events:
		if ev.code in [10, 11]:
			_final_impact = true
			_final_fall = _final_fall or ev.code == 10

	var raw: Array[Rect2] = []
	for snap in replay.snapshots:
		var points := PackedVector2Array()
		for seat in range(replay.seat_count):
			var unit := snap.units[seat]
			if unit.alive:
				points.append(unit.pos / 1000.0)
			elif _death_step[seat] >= 0 and snap.step - _death_step[seat] <= 10:
				points.append(_death_pos[seat] / 1000.0)
		var arena := _active_arena_bounds(snap.wave)
		var bounds := Rect2(arena.get_center(), Vector2.ZERO)
		if not points.is_empty():
			bounds = Rect2(points[0], Vector2.ZERO)
			for p in points:
				bounds = bounds.expand(p)
		if replay.seat_count == 4:
			# Keep the crossing lanes and the shrinking live deck in a four-way broadcast.
			var context := arena.size * Vector2(0.67, 0.63)
			bounds = bounds.merge(Rect2(arena.get_center() - context * 0.5, context))
		raw.append(bounds)

	# Dilate the footage first, then average its edges. Every rectangle entering
	# the average contains the current subjects, even across instantaneous warps.
	# The symmetric window opens the frame before a dash and eases shut afterwards.
	var padded: Array[Rect2] = []
	for i in range(raw.size()):
		var wide := raw[i]
		for j in range(maxi(0, i - TRACK_RADIUS), mini(_last_step, i + TRACK_RADIUS) + 1):
			wide = wide.merge(raw[j])
		padded.append(wide)
	for i in range(raw.size()):
		var corner := Vector2.ZERO
		var extent := Vector2.ZERO
		var weight_sum := 0.0
		for offset in range(-TRACK_RADIUS, TRACK_RADIUS + 1):
			var rect := padded[clampi(i + offset, 0, _last_step)]
			var weight := float(TRACK_RADIUS + 1 - absi(offset))
			corner += rect.position * weight
			extent += rect.size * weight
			weight_sum += weight
		_shot_track.append(Rect2(corner / weight_sum, extent / weight_sum))

	if replay.winner >= 0:
		var win_pos := replay.snapshots[_last_step].units[replay.winner].pos / 1000.0
		_victory_yaw_deg = _pick_clear_victory_yaw(win_pos)


func _pick_clear_victory_yaw(win_pos: Vector2) -> float:
	# Test the hero's near shoulder and torso, where a 1.14 m cover can hide
	# this low-angle portrait. Prefer staying on the broadcast side of the deck.
	var cell_m := float(replay.cfg.CELL) / 1000.0
	var wave := replay.snapshots[_last_step].wave
	var best_yaw := ARENA_YAW
	var best_cost := INF
	for offset: float in [18.0, -18.0, 36.0, -36.0, 60.0, -60.0, 95.0, -95.0, 145.0, -145.0]:
		var yaw := ARENA_YAW + offset
		var cost := absf(offset) * 0.004
		for arc: float in [0.0, 7.0]:
			var ang := deg_to_rad(yaw + arc)
			var back := Vector2(sin(ang), cos(ang))
			var right := Vector2(back.y, -back.x)
			for across: float in [-0.28, 0.0, 0.28]:
				for i in range(1, 10):
					var p := win_pos + back * (float(i) * 0.22) + right * across
					var cell := Vector2i((p / cell_m).floor())
					if cell.x < 0 or cell.x >= replay.cols or cell.y < 0 or cell.y >= replay.rows:
						continue
					if replay.terrain[cell.y][cell.x] == "#":
						var w := replay.waves[cell.y][cell.x]
						if w == "." or int(w) > wave:
							cost += (10.0 - float(i)) * 0.1
		if cost < best_cost:
			best_cost = cost
			best_yaw = yaw
	return best_yaw


func _has_hold_event(step_i: int) -> bool:
	if step_i < 0 or step_i >= replay.snapshots.size():
		return false
	for ev in replay.snapshots[step_i].events:
		if HOLD_FRAMES.has(ev.code):
			return true
		if step_i == _last_step and ev.code in [10, 11]:
			return true
	return false


func _step_shake(gt: float, step_i: int) -> float:
	var best := 0.0
	var lo := maxi(0, step_i - 5)
	var hi := mini(_last_step, step_i)
	for s in range(lo, hi + 1):
		var age := gt - float(s)
		if age < 0.0 or age > 5.0:
			continue
		for ev in replay.snapshots[s].events:
			var amp := 0.0
			match ev.code:
				8: amp = 0.48
				7: amp = 0.34
				11: amp = 0.42
				6: amp = 0.24
				12: amp = 0.22
				3:
					if ev.damage >= 18:
						amp = 0.16
			if amp > 0.0:
				best = maxf(best, amp * exp(-age * 0.72))
	return best


func _outro_blend(seconds: float) -> float:
	# Let the body cross the lip of the abyss before leaving for the winner.
	var settle := 0.50 if _final_fall else 0.16
	return _ease((seconds - settle) / (1.70 - settle))


func _outro_yaw(seconds: float, battle_yaw: float, blend: float) -> float:
	var orbit := 7.0 * _ease((seconds - 1.02) / (OUTRO_SECONDS - 1.02))
	return lerpf(battle_yaw, _victory_yaw_deg, blend) + orbit * blend


func _combat_yaw(center_x: float) -> float:
	return ARENA_YAW + 6.0 * clampf(center_x / _field_w_m - 0.5, -0.5, 0.5)


func _plan_alternate_yaw() -> void:
	_alternate_yaw = ARENA_YAW
	if shot == "duel":
		# Lock the screen direction across the cut. The finish's attack axis
		# determines the side of the fighters to expose to the lens.
		var finale := replay.snapshots[_last_step]
		var axis: Vector2 = finale.units[1].pos - finale.units[0].pos
		for ev in finale.events:
			if ev.code in [8, 11] and ev.actor >= 0 and ev.target >= 0 and ev.actor != ev.target:
				axis = finale.units[ev.target].pos - finale.units[ev.actor].pos
		if axis.length_squared() > 1.0:
			var yaw := rad_to_deg(atan2(-axis.y, axis.x))
			_alternate_yaw = yaw if sin(deg_to_rad(yaw)) < 0.0 else yaw + 180.0
	elif shot == "follow":
		# Establish the shoulder side from travel into the last incident.
		# An eliminated unit may spin, which must never spin its camera.
		var last := _death_step[subject] if _death_step[subject] >= 0 else _last_step
		var end := replay.snapshots[last].units[subject]
		var travel: Vector2 = end.pos - replay.snapshots[maxi(0, last - 6)].units[subject].pos
		if travel.length_squared() < 40000.0:
			travel = end.aim
		_alternate_yaw = rad_to_deg(_aim_to_yaw(travel)) + 38.0


func _alternate_camera(frame_idx: int, rect: Rect2, aspect: float) -> Dictionary:
	var sample := frames[frame_idx]
	var center := rect.get_center()
	var yaw := ARENA_YAW
	var pitch := 73.0
	var target := Vector3(center.x, 0.72, center.y)
	var floor_y := -0.60
	var ceiling_y := 2.65
	var min_dist := 13.0
	var following_fall := false
	if shot == "duel":
		var finish := _ease((sample.gt - float(_last_step) + 20.0) / 28.0)
		yaw = _alternate_yaw + 10.0 * finish
		pitch = lerpf(28.0, 20.0, finish)
		target.y = 1.23
		min_dist = lerpf(8.5, 7.3, finish)
	elif shot == "follow":
		var pose := eval_pose(subject, frame_idx)
		following_fall = pose.falling
		yaw = _alternate_yaw
		pitch = lerpf(28.0, 47.0, _ease(pose.fallen_t / 0.70))
		var heading := deg_to_rad(yaw - 38.0)
		var look_ahead := Vector3(-sin(heading), 0.0, -cos(heading)) * 0.55
		target = Vector3(pose.pos.x, maxf(-2.4, pose.pos.y + 0.95), pose.pos.z) + look_ahead
		floor_y = target.y - 1.20
		ceiling_y = target.y + 1.54
		min_dist = 5.8
		rect = Rect2(Vector2(pose.pos.x, pose.pos.z) - Vector2.ONE * 0.62, Vector2.ONE * 1.24)
		if sample.is_intro:
			target.y += 0.8
			ceiling_y += 0.8

	var yaw_rad := deg_to_rad(yaw)
	var pitch_rad := deg_to_rad(pitch)
	var back := Vector3(sin(yaw_rad) * cos(pitch_rad), sin(pitch_rad), cos(yaw_rad) * cos(pitch_rad))
	var distance := maxf(min_dist, _fit_distance(rect.grow(1.0), floor_y, ceiling_y, target, yaw_rad, pitch_rad, maxf(0.1, aspect)))
	var seconds := float(frame_idx) / float(fps)
	var right := Vector3(cos(yaw_rad), 0.0, -sin(yaw_rad))
	var kick := right * sin(TAU * 8.5 * seconds) * sample.shake * 0.10
	var eye := target + back * distance + kick
	if following_fall:
		# Keep looking over the abyss lip once the subject drops below deck.
		eye.y = maxf(eye.y, 2.3)
	return {"eye": eye, "target": target + kick, "fov": FOV_DEG, "pitch": pitch}


func _fit_distance(rect: Rect2, low: float, high: float, target: Vector3, yaw: float, pitch: float, aspect: float) -> float:
	# In camera coordinates each corner has depth distance - p.dot(back).
	# Solve the perspective inequalities directly, including the HUD's headroom.
	var back := Vector3(sin(yaw) * cos(pitch), sin(pitch), cos(yaw) * cos(pitch))
	var right := Vector3(cos(yaw), 0.0, -sin(yaw))
	var up := back.cross(right)
	var tan_v := tan(deg_to_rad(FOV_DEG) * 0.5)
	var tan_h := tan_v * aspect
	var distance := 0.0
	for x: float in [rect.position.x, rect.end.x]:
		for z: float in [rect.position.y, rect.end.y]:
			for y: float in [low, high]:
				var p := Vector3(x, y, z) - target
				var height := p.dot(up)
				var wide := absf(p.dot(right)) / (0.90 * tan_h)
				var tall := maxf(height / 0.66, -height / 0.87) / tan_v
				distance = maxf(distance, p.dot(back) + maxf(wide, tall))
	return distance


func first_person_eye_frame(frame_idx: int) -> int:
	if shot != FIRST_PERSON:
		return -1
	var sample := frames[frame_idx]
	if sample.is_intro or sample.is_outro:
		return -1
	if replay.snapshots[sample.step].units[subject].alive:
		return frame_idx
	var death_step := _death_step[subject]
	if death_step < 0 or sample.step < death_step:
		return -1
	var death_frame := step_first_frame[death_step]
	if frame_idx - death_frame < ceili(DEFEAT_POV_SECONDS * fps):
		# Hold the last live eye while the knockout or fall plays out in the world.
		return maxi(0, death_frame - 1)
	return -1


func compute_camera(frame_idx: int, aspect: float = 16.0 / 9.0) -> Dictionary:
	var i := clampi(frame_idx, 0, frames.size() - 1)
	var s := frames[i]
	var a := _shot_track[s.step]
	var b := _shot_track[mini(s.step + 1, _last_step)]
	var rect := Rect2(a.position.lerp(b.position, s.frac), a.size.lerp(b.size, s.frac))
	if shot != "broadcast" and shot != FIRST_PERSON:
		return _alternate_camera(i, rect, aspect)
	var center := rect.get_center()
	var battle_yaw := _combat_yaw(center.x)
	var yaw := battle_yaw
	var pitch := 47.0 if replay.seat_count == 4 else 37.0
	var action_gt := minf(s.gt, _last_step)
	var finish := 0.0
	if _final_impact:
		finish = _ease((action_gt - maxf(0.0, _last_step - 14.0)) / 14.0)
	pitch += minf(rect.size.y / _field_h_m, 1.0) * 4.5 - finish * 3.5
	var target := Vector3(center.x, 1.25, center.y - 0.45)
	var fall_margin := 0.0
	for seat in range(replay.seat_count):
		if _death_code[seat] == 10:
			var age := action_gt - _death_step[seat]
			var margin := _ease((age + 12.0) / 12.0) * (1.0 - _ease((age - 10.0) / 12.0))
			fall_margin = maxf(fall_margin, margin)
	var low := lerpf(-0.55, -2.45, fall_margin)
	var high := 2.75
	var min_distance := 16.8 if replay.seat_count == 4 else 12.2
	if s.is_intro:
		# The last pilot is still overhead when the first one lands. Frame the
		# incoming drop corridor and ease down to the exact first battle shot.
		var last_entry := _drop_land_gt[replay.seat_count - 1] - 9.0
		var air := 1.0 - _ease((s.gt - last_entry) / -last_entry)
		target.y += 3.5 * air
		high += 9.7 * air
		pitch -= 7.0 * air
		yaw += 6.0 * air
	var dist := maxf(min_distance - finish * 0.7, _fit_distance(rect.grow(1.15),
		low, high, target, deg_to_rad(yaw), deg_to_rad(pitch), maxf(0.1, aspect)))

	if s.is_outro and replay.winner >= 0:
		var seconds := (s.gt - float(_last_step)) / STEP_RATE
		var blend := _outro_blend(seconds)
		var win := replay.snapshots[_last_step].units[replay.winner].pos / 1000.0
		yaw = _outro_yaw(seconds, battle_yaw, blend)
		pitch = lerpf(pitch, 21.0, blend)
		# Small off-centre hero composition leaves room for the raised weapon.
		var hero_right := Vector3(cos(deg_to_rad(yaw)), 0.0, -sin(deg_to_rad(yaw)))
		var hero_target := Vector3(win.x, 1.30, win.y) + hero_right * 0.23
		target = target.lerp(hero_target, blend)
		var hero_dist := maxf(5.75, 4.5 / maxf(0.1, aspect))
		dist = lerpf(dist, hero_dist, blend)

	var yaw_rad := deg_to_rad(yaw)
	var pitch_rad := deg_to_rad(pitch)
	var back := Vector3(sin(yaw_rad) * cos(pitch_rad), sin(pitch_rad), cos(yaw_rad) * cos(pitch_rad))
	var eye := target + back * dist
	if s.shake > 0.005:
		# A short transverse impulse in screen space, independent of the chosen FPS.
		var seconds := float(i) / float(fps)
		var right := Vector3(cos(yaw_rad), 0.0, -sin(yaw_rad))
		var up := back.cross(right)
		var kick := (right * sin(TAU * 8.5 * seconds) * 0.13 + up * sin(TAU * 7.0 * seconds + 0.8) * 0.075) * s.shake
		eye += kick
		target += kick
	return {"eye": eye, "target": target, "fov": FOV_DEG, "pitch": pitch}


func _active_arena_bounds(active_wave: int) -> Rect2:
	if _wave_bounds.has(active_wave):
		return _wave_bounds[active_wave]
	var min_x := float(replay.cols)
	var max_x := 0.0
	var min_y := float(replay.rows)
	var max_y := 0.0
	var cell_m := float(replay.cfg.CELL) / 1000.0
	for y in range(replay.rows):
		var trow := replay.terrain[y]
		var wrow := replay.waves[y]
		for x in range(replay.cols):
			if trow[x] == "~":
				continue
			var wc := wrow[x]
			if wc != "." and int(wc) <= active_wave:
				continue
			min_x = minf(min_x, float(x))
			max_x = maxf(max_x, float(x + 1))
			min_y = minf(min_y, float(y))
			max_y = maxf(max_y, float(y + 1))
	var result := Rect2(0.0, 0.0, _field_w_m, _field_h_m)
	if min_x < max_x:
		result = Rect2(min_x * cell_m, min_y * cell_m, (max_x - min_x) * cell_m, (max_y - min_y) * cell_m)
	_wave_bounds[active_wave] = result
	return result


func eval_pose(seat: int, frame_idx: int) -> UnitPose:
	var f_idx := clampi(frame_idx, 0, frames.size() - 1)
	var sample := frames[f_idx]
	# Stepped ("one-on-twos", VOX_HOLD=2) frame index for crisp toy limb animation
	var held_idx := f_idx - (f_idx % stepped_hold)
	var h_sample := frames[clampi(held_idx, 0, frames.size() - 1)]

	var pose := UnitPose.new()
	var gt := sample.gt
	var hgt := h_sample.gt
	var s0 := replay.snapshots[sample.step]
	var s1 := replay.snapshots[mini(sample.step + 1, _last_step)]
	var u0 := s0.units[seat]
	var u1 := s1.units[seat]
	var kit := replay.loadouts[seat] if seat < replay.loadouts.size() else null

	# Continuous position & yaw (NEVER stepped so motion is buttery smooth)
	var p2 := u0.pos.lerp(u1.pos, sample.frac) if (u0.alive and u1.alive) else u0.pos
	var p_m := p2 / 1000.0
	var yaw0 := _aim_to_yaw(u0.aim)
	var yaw1 := _aim_to_yaw(u1.aim)
	pose.yaw = _angle_lerp(yaw0, yaw1, sample.frac) if (u0.alive and u1.alive) else yaw0
	pose.pos = Vector3(p_m.x, 0.0, p_m.y)

	# 1) AIR-DROP INTRO (gt < 0)
	if sample.is_intro:
		var t_land := _drop_land_gt[seat]
		if gt < t_land - 9.0:
			pose.visible = false
			return pose
		if gt < t_land:
			var u := _clampf((gt - (t_land - 9.0)) / 9.0, 0.0, 1.0)
			# High-speed drop with thruster braking near touchdown
			var y_h := pow(1.0 - u, 1.85) * 9.5
			pose.pos.y = y_h
			pose.scale_vec = Vector3(0.88, 1.24, 0.88).lerp(Vector3.ONE, _ease(u))
			pose.lean = 0.22 * (1.0 - u)
			pose.arm_l_pitch = -0.65
			pose.arm_r_pitch = -0.55
			pose.leg_l_pitch = 0.35
			pose.leg_r_pitch = -0.25
			pose.booster_power = 1.65 if u > 0.45 else 0.75
			pose.booster_burst = u > 0.52
			pose.expression = 1
			return pose
		else:
			var after := gt - t_land
			var sq := exp(-after * 0.65) * cos(after * 1.45)
			pose.scale_vec = Vector3(1.0 + 0.26 * sq, 1.0 - 0.30 * sq, 1.0 + 0.26 * sq)
			pose.lean = 0.28 * exp(-after * 0.75)
			pose.booster_power = maxf(0.18, 1.1 * exp(-after * 0.9))
			pose.expression = 0
			return pose

	# 2) ELIMINATION (ABYSS FALL or HP KO)
	var d_step := _death_step[seat]
	if d_step >= 0 and gt >= float(d_step) - 0.01:
		var d_age := maxf(0.0, gt - float(d_step))
		var d_sec := d_age / STEP_RATE
		var dp := _death_pos[seat] / 1000.0
		pose.pos = Vector3(dp.x, 0.0, dp.y)
		pose.expression = 2
		if _death_code[seat] == 10:
			# Abyss fall: brief rim flail then spinning plummet into clouds!
			pose.falling = true
			pose.fallen_t = d_sec
			var fall_y := -0.5 * FALL_GRAVITY * d_sec * d_sec
			pose.pos.y = fall_y
			pose.yaw += d_sec * 6.2
			pose.lean = minf(1.25, d_sec * 2.4)
			pose.roll = sin(d_sec * 16.0) * 0.45
			pose.arm_l_pitch = -2.2 + sin(d_sec * 28.0) * 0.6
			pose.arm_r_pitch = -2.2 - sin(d_sec * 28.0) * 0.6
			pose.leg_l_pitch = sin(d_sec * 24.0) * 0.7
			pose.leg_r_pitch = -sin(d_sec * 24.0) * 0.7
			pose.booster_power = 0.0
			pose.visible = fall_y > -16.0
			return pose
		else:
			# HP_KO: dramatic pop-up and topple onto deck with smoking spark finish
			pose.ko_t = d_sec
			var pop := maxf(0.0, 1.45 * d_sec - 4.8 * d_sec * d_sec)
			pose.pos.y = pop
			var fall_u := _eout(minf(1.0, d_sec / 0.42))
			pose.lean = lerpf(0.0, -1.48, fall_u)
			pose.roll = lerpf(0.0, 0.32 if (seat % 2 == 0) else -0.32, fall_u)
			pose.arm_l_pitch = -0.9 * fall_u
			pose.arm_r_pitch = -0.6 * fall_u
			pose.flash = clampf(1.0 - d_sec / 0.16, 0.0, 1.0)
			pose.booster_power = 0.0
			var fade_u := _clampf((d_sec - 1.15) / 0.45, 0.0, 1.0)
			pose.scale_vec = Vector3.ONE * (1.0 - _ease(fade_u))
			pose.visible = fade_u < 0.98
			return pose

	# 3) VICTORY OUTRO POSE (winner smoothly turns toward the camera & celebrates!)
	if sample.is_outro and seat == replay.winner and u0.alive:
		var t_v := maxf(0.0, (hgt - float(_last_step)) / STEP_RATE)
		var cam_time := (gt - float(_last_step)) / STEP_RATE
		var battle_yaw := _combat_yaw(_shot_track[_last_step].get_center().x)
		var cam_yaw_rad := deg_to_rad(_outro_yaw(cam_time, battle_yaw, _outro_blend(cam_time)))
		# Camera sits along (+sin(cam_yaw), +cos(cam_yaw)), so facing camera means aiming toward that vector!
		var face_cam_yaw := atan2(-sin(cam_yaw_rad), -cos(cam_yaw_rad))
		pose.yaw = _angle_lerp(pose.yaw, face_cam_yaw, _ease(minf(1.0, t_v * 2.4)))
		var bounce := absf(sin(t_v * 5.2))
		pose.hop = bounce * 0.24
		pose.scale_vec = Vector3(1.0 - 0.08 * bounce, 1.0 + 0.11 * bounce, 1.0 - 0.08 * bounce)
		pose.arm_r_pitch = -1.65 - 0.28 * sin(t_v * 5.2)
		pose.arm_l_pitch = -0.45 + 0.2 * sin(t_v * 5.2)
		pose.head_pitch = -0.14
		pose.booster_power = 0.35 + 0.25 * bounce
		pose.expression = 3
		return pose

	# 4) LIVE COMBAT POSE (evaluated at stepped hgt for crisp one-on-twos limbs!)
	var hs0 := replay.snapshots[h_sample.step]
	var hu := hs0.units[seat]
	var vel_m := hu.velocity / 1000.0
	var spd := vel_m.length()
	var fwd := Vector2(-sin(pose.yaw), -cos(pose.yaw))
	var right := Vector2(cos(pose.yaw), -sin(pose.yaw))
	var fwd_spd := vel_m.dot(fwd)
	var side_spd := vel_m.dot(right)

	# Exaggerated high-energy combat locomotion lean, banking & hover-stride!
	pose.lean = _clampf(fwd_spd * 0.65, -0.45, 0.60)
	pose.roll = _clampf(-side_spd * 0.70, -0.48, 0.48)
	if spd > 0.06:
		var phase := hgt * 1.15 + float(seat) * 1.7
		var stride := minf(1.0, spd / 0.48)
		pose.leg_l_pitch = sin(phase) * 0.85 * stride
		pose.leg_r_pitch = -sin(phase) * 0.85 * stride
		pose.hop = absf(sin(phase)) * 0.14 * stride
		pose.arm_l_pitch = -sin(phase) * 0.48 * stride
		pose.arm_r_pitch = sin(phase) * 0.38 * stride
	else:
		var breathe := sin(hgt * 0.38 + float(seat) * 1.1)
		pose.scale_vec = Vector3(1.0 + 0.035 * breathe, 1.0 - 0.035 * breathe, 1.0 + 0.035 * breathe)

	pose.booster_power = _clampf(0.28 + spd * 1.65, 0.28, 1.95)
	pose.qb_iframe = hu.qb_iframe
	pose.slowed = hu.slow_t > 0
	pose.staggered = hu.mode == "STAGGER"

	# Lookahead anticipation + punchy firing recoil snap!
	var f_arr: PackedInt32Array = _fire_steps[seat]
	for fs in f_arr:
		var dt := hgt - float(fs)
		if dt >= -2.5 and dt < 0.0:
			var w := 1.0 - absf(dt) / 2.5
			pose.lean -= 0.18 * w
			pose.arm_l_pitch -= 0.65 * w
			pose.expression = 1
		elif dt >= 0.0 and dt < 3.6:
			var kick := exp(-dt * 0.85)
			pose.lean -= 0.38 * kick
			pose.pod_recoil = maxf(pose.pod_recoil, kick)
			pose.arm_l_pitch -= 0.92 * kick
			pose.scale_vec *= Vector3(1.0 + 0.14 * kick, 1.0 - 0.11 * kick, 1.0 + 0.14 * kick)
			pose.expression = 1

	# Explosive Quick Boost (QB) lunge stretch + turbo flare!
	if hu.mode == "QB":
		pose.lean = 0.72
		pose.scale_vec = Vector3(0.80, 0.88, 1.42)
		pose.hop = 0.28
		pose.booster_power = 3.10
		pose.booster_burst = true
		pose.arm_l_pitch = 0.85
		pose.arm_r_pitch = 0.85
		pose.leg_l_pitch = 0.65
		pose.leg_r_pitch = 0.85
		pose.expression = 1

	# CAST_LOCK (heavy stance fire windup)
	if hu.mode == "CAST_LOCK":
		var charge := _clampf(float(hu.ph) / 4.0, 0.15, 1.0)
		pose.cast_charge = charge
		pose.lean = -0.28 * charge
		pose.scale_vec = Vector3(1.0 + 0.18 * charge, 1.0 - 0.20 * charge, 1.0 + 0.18 * charge)
		pose.arm_l_pitch = -1.45 * charge
		pose.expression = 1

	# GUARD (pulse shield brace)
	if hu.mode == "GUARD":
		pose.guard_alpha = 1.0 if hu.guard_t > 0 else 0.38
		pose.arm_l_pitch = -1.45
		pose.arm_l_yaw = 0.72
		pose.lean = -0.14
		pose.scale_vec *= Vector3(1.10, 0.90, 1.10)

	# MELEE (bold anime-mech windup anticipation -> explosive wide cleave!)
	if hu.mode == "MELEE":
		var pre := 6
		if kit != null:
			if kit.melee_id == "PILE_BUNKER":
				pre = 8
			elif kit.melee_id == "LASER_WHIP":
				pre = 5
			if kit.booster_id == "ASSAULT_BOOSTER":
				pre -= 1
		pose.expression = 1
		if hu.ph <= pre:
			var ch := _clampf(float(hu.ph) / maxf(1.0, float(pre)), 0.1, 1.0)
			pose.melee_charge = ch
			if kit != null and kit.melee_id == "PILE_BUNKER":
				pose.lean = 0.45 * ch
				pose.twist = -1.05 * ch
				pose.arm_r_pitch = -1.65 * ch
				pose.arm_r_yaw = -0.78 * ch
				pose.scale_vec = Vector3(1.0 + 0.24 * ch, 1.0 - 0.30 * ch, 1.0 + 0.24 * ch)
			else:
				pose.twist = -1.18 * ch
				pose.lean = -0.26 * ch
				pose.arm_r_pitch = -2.45 * ch
				pose.arm_r_yaw = -1.10 * ch
				pose.scale_vec = Vector3(0.90, 1.16, 0.90)
			pose.booster_power = maxf(pose.booster_power, 1.65 + 0.9 * ch)
		else:
			var active_t := _clampf(float(hu.ph - pre) / 4.0, 0.0, 1.0)
			pose.melee_active = hu.ph <= pre + 3
			pose.melee_swing = 1.0 - active_t
			pose.twist = lerpf(1.32, 0.35, active_t)
			pose.lean = lerpf(0.62, 0.14, active_t)
			pose.arm_r_pitch = lerpf(-1.55, -0.40, active_t)
			pose.arm_r_yaw = lerpf(1.65, 0.45, active_t)
			pose.scale_vec = Vector3(1.22, 0.82, 1.28).lerp(Vector3.ONE, active_t)
			pose.booster_power = 2.6 * (1.0 - active_t)
			pose.booster_burst = active_t < 0.50

	# STAGGER (ACS Overload — dramatic slumped wobble!)
	if hu.mode == "STAGGER":
		pose.staggered = true
		pose.expression = 2
		pose.lean = 0.48 + 0.12 * sin(hgt * 1.6)
		pose.roll = 0.24 * sin(hgt * 2.2 + float(seat))
		pose.head_pitch = 0.48
		pose.head_yaw = 0.32 * sin(hgt * 2.5)
		pose.arm_l_pitch = 0.65
		pose.arm_r_pitch = 0.65
		pose.scale_vec = Vector3(1.14, 0.80, 1.14)
		pose.booster_power = 0.0

	# Continuous hit flash (smooth 30fps white impact flash!)
	var h_arr: PackedInt32Array = _hit_steps[seat]
	for hs in h_arr:
		var dt := gt - float(hs)
		if dt >= 0.0 and dt < 2.4:
			pose.flash = maxf(pose.flash, clampf(1.0 - dt / 2.4, 0.0, 1.0))

	return pose
