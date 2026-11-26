extends Node2D

const Replay := preload("res://m1_replay.gd")
const STEP_RATE := 20
const FALL_SECONDS := 0.4
const LOGICAL_SIZE := Vector2(1280, 720)
const DUEL_ARENA := Rect2(24, 156, 1232, 494)
const FFA_ARENA := Rect2(24, 148, 1232, 414)
const BG := Color("#0A1018")
const PANEL := Color("#101923")
const RULE := Color("#27384C")
const INK := Color("#EDF6FE")
const MUTED := Color("#849AB2")
const VOID := Color("#090C12")
const DECK := Color("#161C26")
const WALL := Color("#283345")
const WALL_EDGE := Color("#4C6482")
const FOCUS := Color("#2EE6FF")
const ALERT := Color("#FF4E37")
const GOLD := Color("#FFB454")
const TEAM := [Color("#38E8FF"), Color("#FF7A2F"), Color("#C492FF"), Color("#89ED75")]
const HOLD := {6: 2, 7: 3, 8: 4}
const EVENT_LABELS := {
	1: "EV_FIRE", 2: "EV_QB", 3: "EV_HIT", 4: "EV_RICOCHET",
	5: "EV_SHIELD_BLOCK", 6: "EV_SHIELD_BREAK", 7: "EV_STAGGER", 8: "EV_DIRECT_HIT",
	9: "EV_TRIGGER", 10: "EV_FALL", 11: "EV_DEAD", 12: "EV_SHRINK", 13: "EV_GEOMETRY", 14: "EV_OS",
}

class Camera:
	var origin: Vector2
	var scale: float
	var world: Rect2

	func screen(pos: Vector2) -> Vector2:
		return origin + pos * scale

var replay: Replay
var arena_rect := DUEL_ARENA
var fps: int
var pov: int
var font: Font
var canvas_origin := Vector2.ZERO
var canvas_scale := 1.0
var frame := -1
var intro_frames := 0
var display_steps := PackedInt32Array()
var fractions := PackedFloat32Array()
var first_frames := PackedInt32Array()
var shrink_first_frames := {}


func setup(data: Replay, film_fps: int, observer: int, intro := 0) -> void:
	replay = data
	arena_rect = FFA_ARENA if replay.seat_count == 4 else DUEL_ARENA
	fps = film_fps
	pov = observer
	intro_frames = maxi(0, intro)
	shrink_first_frames.clear()
	for _k in range(intro_frames):
		display_steps.append(-1)
		fractions.append(0.0)
	for snap in replay.snapshots:
		first_frames.append(display_steps.size())
		for ev in snap.events:
			if ev.code == 12:
				shrink_first_frames[ev.aux] = display_steps.size()
		var hold := _hold_frames(snap)
		var begin := ceili(float(snap.step * fps) / STEP_RATE)
		var finish := ceili(float((snap.step + 1) * fps) / STEP_RATE)
		var last := snap.step == replay.snapshots.size() - 1
		var count := hold if hold > 0 else finish - begin
		if last:
			count += ceili(fps * 1.4)
		for i in range(count):
			var fraction := 0.0
			if hold == 0 and not last:
				fraction = float((begin + i) * STEP_RATE - snap.step * fps) / fps
			display_steps.append(snap.step)
			fractions.append(fraction)


func _hold_frames(snap: Replay.Snapshot) -> int:
	var hold := 0
	for event in snap.events:
		hold = maxi(hold, int(HOLD.get(event.code, 0)))
	return hold


func print_audit() -> void:
	for snap in replay.snapshots:
		var terminal := snap.step == replay.snapshots.size() - 1
		if snap.step not in [0, 1, 11, 37, 63, 89, 115, 120, 127] and _hold_frames(snap) == 0 and not terminal:
			continue
		var first := first_frames[snap.step]
		var last := display_steps.size() - 1 if terminal else first_frames[snap.step + 1] - 1
		var labels := PackedStringArray()
		for event in snap.events:
			labels.append("%s(%d/%d)" % [event.source if event.code == 14 else EVENT_LABELS[event.code], event.damage, event.impact])
		var units := PackedStringArray()
		for unit in snap.units:
			units.append("P%d ap=%d acs=%d mode=%s ph=%d alive=%d seen_t=%d stagger_t=%d" % [
				unit.seat, unit.ap, unit.attn, unit.mode, unit.ph, int(unit.alive), unit.seen_t, unit.stagger_t])
		var end := "END %d %d %s" % [snap.step, replay.winner, replay.reason] if terminal else "-"
		var rules := "M2" if replay.engine_id == "overclock-m2" else "M1"
		print("%s_AUDIT S%d frame=%d..%d hold=%d %s events=[%s] %s" % [
			rules, snap.step, first, last, _hold_frames(snap), " | ".join(units), ", ".join(labels), end])


func _ready() -> void:
	font = ThemeDB.fallback_font
	Engine.max_fps = fps


func _process(_delta: float) -> void:
	frame += 1
	queue_redraw()
	if frame == display_steps.size() - 1:
		set_process(false)
		get_tree().quit()


func _draw() -> void:
	if frame < 0 or frame >= display_steps.size():
		return
	var size := get_viewport_rect().size
	canvas_scale = minf(size.x / LOGICAL_SIZE.x, size.y / LOGICAL_SIZE.y)
	canvas_origin = (size - LOGICAL_SIZE * canvas_scale) * 0.5
	draw_rect(Rect2(Vector2.ZERO, size), BG)

	var step := display_steps[frame]
	if step < 0:
		_screen()
		_draw_intro_card()
		return
	var snap := replay.snapshots[step]
	var next := replay.snapshots[mini(step + 1, replay.snapshots.size() - 1)]
	var fraction := fractions[frame]
	var positions := PackedVector2Array()
	for seat in range(replay.seat_count):
		var current := snap.units[seat]
		var future := next.units[seat]
		positions.append(current.pos.lerp(future.pos, fraction) if current.alive and not _phase_jump(next, seat) else current.pos)

	var effects := _recent_events(step)
	var camera := _make_camera(positions, effects, snap)
	_screen()
	draw_rect(arena_rect, VOID)
	draw_set_transform(canvas_origin + camera.origin * canvas_scale, 0.0, Vector2.ONE * canvas_scale * camera.scale)
	_draw_map(snap, camera.world)
	_draw_focus_tethers(snap, positions)
	_draw_pov(snap, positions)
	_draw_projectiles(snap, next, fraction)
	for seat in range(replay.seat_count):
		if snap.units[seat].alive:
			_draw_unit(snap.units[seat], positions[seat], snap.step)
	_draw_world_effects(effects)

	_screen()
	_draw_border()
	_draw_stagger_vignette(effects)
	_draw_unit_labels(snap, camera, positions)
	_draw_event_labels(effects, camera)
	_draw_kill_feed(step)
	_draw_hud(snap)


func _screen() -> void:
	draw_set_transform(canvas_origin, 0.0, Vector2.ONE * canvas_scale)


func _recent_events(step: int) -> Array[Replay.Event]:
	var out: Array[Replay.Event] = []
	for i in range(maxi(0, step - 16), step + 1):
		out.append_array(replay.snapshots[i].events)
	return out


func _age(event: Replay.Event) -> int:
	return frame - first_frames[event.step]


func _fall_progress(event: Replay.Event) -> float:
	return float(_age(event)) / (FALL_SECONDS * fps)


func _fall_position(event: Replay.Event, progress: float) -> Vector2:
	var before := replay.snapshots[event.step - 1].units[event.target].pos
	return event.pos + (event.pos - before) * progress


func _phase_jump(snap: Replay.Snapshot, seat: int) -> bool:
	for e in snap.events:
		if e.code == 13 and e.source == "PHASE_ANCHOR" and e.actor == seat:
			return true
	return false


func _make_camera(positions: PackedVector2Array, effects: Array[Replay.Event], snap: Replay.Snapshot) -> Camera:
	var delta := (positions[1] - positions[0]).abs()
	var center := (positions[0] + positions[1]) * 0.5
	if replay.seat_count == 4:
		var bounds := Rect2()
		var found := false
		for unit in snap.units:
			if unit.alive:
				bounds = bounds.expand(positions[unit.seat]) if found else Rect2(positions[unit.seat], Vector2.ZERO)
				found = true
		for event in effects:
			if event.code in [10, 11] and _age(event) < 12:
				bounds = bounds.expand(event.pos) if found else Rect2(event.pos, Vector2.ZERO)
				found = true
		if found:
			center = bounds.get_center()
			delta = bounds.size
	var camera := Camera.new()
	var field := Vector2(replay.cfg.W, replay.cfg.H)
	var focus_size := Vector2(maxf(delta.x + 5700.0, 11000.0), maxf(delta.y + 4100.0, 4600.0))
	camera.scale = minf(arena_rect.size.x / focus_size.x, arena_rect.size.y / focus_size.y)
	var shake := Vector2.ZERO
	for e in effects:
		var age := _age(e)
		if e.code == 7 and age < 18:
			camera.scale *= 1.0 + sin(PI * float(age) / 18.0) * 0.08
		if e.code == 8 and age < 6:
			var strength := 12.0 * (1.0 - age / 6.0)
			shake += Vector2(sin(age * 2.7 + 1.1), cos(age * 3.2 + 0.8)) * strength
	var span := arena_rect.size / camera.scale
	var half := span * 0.5
	center.x = clampf(center.x, half.x, field.x - half.x) if span.x < field.x else field.x * 0.5
	center.y = clampf(center.y, half.y, field.y - half.y) if span.y < field.y else field.y * 0.5
	camera.origin = arena_rect.get_center() - center * camera.scale + shake
	camera.world = Rect2(center - half - shake / camera.scale, span).grow(400.0)
	return camera


func _tile(x: int, y: int, wave: int) -> String:
	if x < 0 or y < 0 or x >= replay.cols or y >= replay.rows:
		return "~"
	var collapse := replay.waves[y][x]
	if collapse != "." and int(collapse) <= wave:
		return "~"
	return replay.terrain[y][x]


func _draw_map(snap: Replay.Snapshot, bounds: Rect2) -> void:
	var cell := float(replay.cfg.CELL)
	var x0 := maxi(0, floori(bounds.position.x / cell))
	var y0 := maxi(0, floori(bounds.position.y / cell))
	var x1 := mini(replay.cols, ceili(bounds.end.x / cell))
	var y1 := mini(replay.rows, ceili(bounds.end.y / cell))
	var next_wave := snap.wave + 1
	var collapse_step := replay.cfg.SHRINK_START + next_wave * replay.cfg.SHRINK_EVERY + 1
	var warn := next_wave < 6 and collapse_step - snap.step <= 30
	for y in range(y0, y1):
		for x in range(x0, x1):
			var tile := _tile(x, y, snap.wave)
			var rect := Rect2(Vector2(x, y) * cell, Vector2.ONE * cell)
			match tile:
				"~":
					_draw_pit_edges(x, y, snap.wave, rect)
					var w_char := replay.waves[y][x]
					if w_char != "." and shrink_first_frames.has(int(w_char)):
						var col_age := frame - int(shrink_first_frames[int(w_char)])
						var fall_dur := ceili(fps * 0.4)
						if col_age >= 0 and col_age < fall_dur:
							var prog := float(col_age) / float(fall_dur)
							var shrink_r := rect.grow(-cell * 0.42 * prog)
							draw_rect(shrink_r, Color("#1E2836", (1.0 - prog) * 0.85))
							draw_rect(shrink_r, Color(ALERT, (1.0 - prog) * 0.9), false, 20.0)
				"#":
					# Drop shadow onto south-east deck for 2.5D architectural depth.
					draw_rect(Rect2(rect.position + Vector2(55, 65), rect.size), Color(VOID, 0.45))
					draw_rect(rect, WALL)
					draw_rect(rect.grow(-18.0), WALL_EDGE, false, 18.0)
					draw_rect(Rect2(rect.position + Vector2(36, 36), rect.size - Vector2(72, 110)), Color("#324258", 0.55))
					draw_line(rect.position + Vector2(42, 42), rect.position + Vector2(cell - 42, 42), Color("#8AA8C7"), 24)
					draw_line(rect.position + Vector2(45, cell - 56), rect.end - Vector2(45, 56), Color("#0C1420"), 36)
				_:
					var panel := Color("#19222E") if (x / 8 + y / 8) % 2 == 0 else DECK
					draw_rect(rect, panel)
					var edge := Color(0.42, 0.72, 0.95, 0.13) if x % 8 == 0 else Color(1, 1, 1, 0.04)
					if x % 2 == 0:
						draw_line(rect.position, rect.position + Vector2(0, cell), edge, 14.0)
					if y % 2 == 0:
						edge = Color(0.42, 0.72, 0.95, 0.13) if y % 8 == 0 else Color(1, 1, 1, 0.04)
						draw_line(rect.position, rect.position + Vector2(cell, 0), edge, 14.0)
					if x % 8 == 0 and y % 8 == 0:
						draw_circle(rect.position + Vector2(42, 42), 20, Color("#5A6E84", 0.65))
					if tile == "*":
						_draw_focus(rect.get_center(), cell)
					elif tile == "\"":
						_draw_fog(rect, x, y)
			if warn and replay.waves[y][x] == str(next_wave) and tile != "~":
				var pulse := 0.24 + 0.16 * sin(frame * 0.58)
				draw_rect(rect, Color(ALERT, pulse))
				draw_line(rect.position + Vector2(0, cell), rect.position + Vector2(cell, 0), Color(GOLD, pulse + 0.22), 34.0)
				draw_rect(rect.grow(-12.0), Color(ALERT, pulse + 0.3), false, 16.0)


func _draw_pit_edges(x: int, y: int, wave: int, rect: Rect2) -> void:
	var tl := rect.position
	var br := rect.end
	var tr := Vector2(br.x, tl.y)
	var bl := Vector2(tl.x, br.y)
	# Subtle deep reactor-shaft grid inside abyss
	if (x + y) % 2 == 0:
		draw_line(tl + Vector2(60, 60), br - Vector2(60, 60), Color("#121A28", 0.65), 12)
	var hazard_hi := Color(GOLD, 0.68)
	var hazard_lo := Color("#5A3E2A", 0.92)
	if _tile(x - 1, y, wave) != "~":
		draw_line(tl, bl, hazard_lo, 48.0)
		draw_dashed_line(tl + Vector2(12, 0), bl + Vector2(12, 0), hazard_hi, 24.0, 95.0)
	if _tile(x + 1, y, wave) != "~":
		draw_line(tr, br, hazard_lo, 48.0)
		draw_dashed_line(tr - Vector2(12, 0), br - Vector2(12, 0), hazard_hi, 24.0, 95.0)
	if _tile(x, y - 1, wave) != "~":
		draw_line(tl, tr, hazard_lo, 48.0)
		draw_dashed_line(tl + Vector2(0, 12), tr + Vector2(0, 12), hazard_hi, 24.0, 95.0)
	if _tile(x, y + 1, wave) != "~":
		draw_line(bl, br, hazard_lo, 48.0)
		draw_dashed_line(bl - Vector2(0, 12), br - Vector2(0, 12), hazard_hi, 24.0, 95.0)


func _draw_focus(center: Vector2, cell: float) -> void:
	var pulse := 0.62 + 0.22 * sin(frame * 0.14)
	var rot := frame * 0.045
	draw_circle(center, cell * 0.56, Color(FOCUS, 0.06 * pulse))
	draw_circle(center, cell * 0.42, Color(FOCUS, 0.12 * pulse))
	draw_arc(center, cell * 0.34, rot, rot + PI * 1.4, 16, Color(FOCUS, pulse), 30, true)
	draw_arc(center, cell * 0.22, -rot * 1.3, -rot * 1.3 + PI * 1.25, 12, Color(INK, 0.55), 16, true)
	draw_circle(center, cell * 0.10, Color(INK, pulse), true, -1.0, true)


func _draw_focus_tethers(snap: Replay.Snapshot, positions: PackedVector2Array) -> void:
	var cell := float(replay.cfg.CELL)
	for unit in snap.units:
		if not unit.alive:
			continue
		var gx := floori(unit.pos.x / cell)
		var gy := floori(unit.pos.y / cell)
		if _tile(gx, gy, snap.wave) == "*":
			var node_center := (Vector2(gx, gy) + Vector2(0.5, 0.5)) * cell
			var p := positions[unit.seat]
			draw_line(node_center, p, Color(FOCUS, 0.32), 68, true)
			draw_line(node_center, p, Color(INK, 0.78), 22, true)
			draw_arc(p, 520, frame * 0.12, frame * 0.12 + PI * 1.5, 24, Color(FOCUS, 0.65), 24, true)


func _draw_fog(rect: Rect2, x: int, y: int) -> void:
	draw_rect(rect, Color("#24203B", 0.92))
	var drift := posmod(frame * 6 + x * 41 + y * 17, int(rect.size.y))
	var drift2 := posmod(frame * 3 + x * 19 + y * 53, int(rect.size.y))
	draw_line(rect.position + Vector2(0, drift), rect.position + Vector2(rect.size.x, drift), Color("#584F82", 0.58), 22)
	draw_line(rect.position + Vector2(0, drift2), rect.position + Vector2(rect.size.x, drift2), Color(FOCUS, 0.14), 10)
	var px := (x * 71 + y * 37 + frame * 7) % int(rect.size.x)
	draw_rect(Rect2(rect.position + Vector2(px, drift), Vector2(38, 18)), Color("#7A6FB0", 0.45))


func _draw_projectiles(snap: Replay.Snapshot, next: Replay.Snapshot, fraction: float) -> void:
	for projectile: Replay.Projectile in snap.projectiles.values():
		var p := projectile.pos
		if next.projectiles.has(projectile.id):
			p = p.lerp(next.projectiles[projectile.id].pos, fraction)
		var direction := projectile.velocity.normalized()
		if direction.length_squared() < 0.01:
			direction = Vector2.RIGHT
		var color: Color = TEAM[projectile.owner]
		# Multi-step curved / bounce ribbon trail for high-readability trajectories
		if projectile.kind in ["MISSILE", "BAZOOKA", "PULSE_RIFLE", "PHASE_ANCHOR"] or (projectile.flags & 1) != 0:
			var trail := PackedVector2Array([p])
			var max_back := 5 if (projectile.kind == "MISSILE" or (projectile.flags & 1) != 0) else 3
			for back in range(1, max_back + 1):
				var si := snap.step - back
				if si < 0 or not replay.snapshots[si].projectiles.has(projectile.id):
					break
				trail.append(replay.snapshots[si].projectiles[projectile.id].pos)
			if trail.size() >= 2:
				for k in range(trail.size() - 1):
					var fade := 1.0 - float(k) / float(trail.size())
					var tcol := Color(INK, 0.36 * fade) if projectile.kind == "MISSILE" else Color(color, 0.34 * fade)
					var w := (120.0 if projectile.kind == "BAZOOKA" else 76.0) * fade
					draw_line(trail[k], trail[k + 1], tcol, w, true)
					if projectile.flags & 1:
						draw_line(trail[k], trail[k + 1], Color(FOCUS, 0.55 * fade), 24.0 * fade, true)
		match projectile.kind:
			"PRISM_WALL":
				if replay.prism_ends.has(projectile.id):
					var a := replay.prism_ends[projectile.id]
					var b := 2.0 * p - a
					draw_line(a, b, Color(color, 0.24), 190, true)
					draw_line(a, b, Color(FOCUS, 0.85), 54, true)
					draw_line(a, b, Color(INK, 0.90), 18, true)
					draw_circle(a, 75, color)
					draw_circle(b, 75, color)
			"GRAV_WELL":
				draw_circle(p, 2600, Color("#7A52C7", 0.055))
				draw_arc(p, 2600, 0, TAU, 56, Color("#A47CFF", 0.38), 28, true)
				for ring in range(3):
					var radius := 180 + posmod(640 - frame * 18 + ring * 210, 640)
					draw_arc(p, radius, 0.6 * ring + frame * 0.07, PI * 1.65 + 0.6 * ring + frame * 0.07, 24, Color("#C49BFF", 0.88), 48, true)
				draw_circle(p, 220, Color("#24113D", 0.92))
				draw_circle(p, 140, VOID)
			"PROX_MINE":
				var pulse := 0.55 + 0.45 * sin(frame * (0.28 + minf(0.5, projectile.age * 0.015)))
				draw_circle(p, 900, Color(ALERT, 0.045 + 0.03 * pulse))
				draw_arc(p, 900, 0, TAU, 32, Color(ALERT, 0.30 + 0.25 * pulse), 18, true)
				draw_circle(p, 230, Color(color.darkened(0.65)))
				draw_arc(p, 245, -PI / 2, TAU - PI / 2, 9, color, 50, true)
				draw_circle(p, 95, Color(ALERT if pulse > 0.7 else GOLD, 0.95))
			"RETURN_BEACON", "RECON_BEACON":
				var beacon_color := FOCUS if projectile.kind == "RETURN_BEACON" else GOLD
				draw_circle(p, 125, color)
				draw_arc(p, 240, 0, TAU, 32, beacon_color, 32, true)
				if projectile.kind == "RECON_BEACON":
					draw_line(p, p + Vector2.from_angle(frame * 0.1) * 330, beacon_color, 32, true)
			"DRONE_POD":
				var spin := frame * 0.06
				draw_circle(p, 280, Color(color, 0.14))
				draw_circle(p, 210, Color(color.darkened(0.68)))
				draw_arc(p, 240, spin, spin + TAU, 4, color, 52, true)
				draw_circle(p, 90, INK)
			"SHOTGUN_PELLET", "PHASE_ANCHOR":
				var span := 125.0 if projectile.kind == "SHOTGUN_PELLET" else 260.0
				var fill_c := GOLD if projectile.kind == "SHOTGUN_PELLET" else FOCUS
				draw_circle(p, span * 1.15, Color(fill_c, 0.24))
				_body_poly(p, direction.angle(), PackedVector2Array([Vector2(span, 0), Vector2(0, -span * 0.62),
					Vector2(-span, 0), Vector2(0, span * 0.62)]), fill_c, INK, 22)
			"BAZOOKA", "MISSILE":
				var width := 215.0 if projectile.kind == "BAZOOKA" else 140.0
				draw_circle(p - direction * width * 0.8, width * 0.95, Color(GOLD, 0.35))
				_body_poly(p, direction.angle(), PackedVector2Array([Vector2(width, 0), Vector2(-width, -width * 0.65),
					Vector2(-width * 0.55, 0), Vector2(-width, width * 0.65)]), color, INK, 24)
			_:
				draw_line(p - direction * 580.0, p, Color(color, 0.24), 240, true)
				draw_line(p - direction * 400.0, p, Color(color, 0.88), 116, true)
				draw_circle(p, projectile.radius * 1.65, Color(color, 0.38), true, -1.0, true)
				draw_circle(p, projectile.radius, INK, true, -1.0, true)
		# All 8 semantic flag overlays (Spec §7.2 bit 0..7)
		if projectile.flags & 1:  # RICOCHET
			_body_poly(p, PI / 4.0, PackedVector2Array([Vector2(170, 0), Vector2(0, -170), Vector2(-170, 0), Vector2(0, 170)]),
				Color(FOCUS, 0.0), Color(FOCUS, 0.9), 22)
		if projectile.flags & 2:  # HOMING
			draw_arc(p, maxf(180, projectile.radius * 1.9), direction.angle() - 0.55, direction.angle() + 0.55, 8, Color(INK, 0.78), 20, true)
		if projectile.flags & 4:  # HIGH_IMPACT
			draw_arc(p, maxf(175, projectile.radius * 1.75), 0, TAU, 18, GOLD, 26, true)
		if projectile.flags & 8:  # JAMMER
			for g in range(3):
				var off := Vector2(posmod(frame * 37 + g * 83, 180) - 90, posmod(frame * 53 + g * 47, 180) - 90)
				draw_rect(Rect2(p - direction * (140 + g * 80) + off, Vector2(54, 24)), Color("#FF3B9A", 0.75))
		if projectile.flags & 16:  # TRIGGER
			draw_arc(p, maxf(240, projectile.radius * 2.15), frame * 0.10, frame * 0.10 + PI * 1.5, 14, color, 30, true)
		if projectile.flags & 32:  # OVERCLOCK
			draw_arc(p, maxf(210, projectile.radius * 2.0), 0, TAU, 20, Color(ALERT, 0.88), 28, true)
		if projectile.flags & 64:  # EMP_SLOW
			draw_polyline(PackedVector2Array([p + Vector2(90, -145), p + Vector2(12, -18),
				p + Vector2(80, -25), p + Vector2(-8, 165)]), Color("#B1E5FF"), 34, true)
		if projectile.flags & 128:  # PIERCE
			var tip := p + direction * maxf(180, projectile.radius * 1.9)
			draw_line(p, tip, Color(INK, 0.95), 26, true)


func _body_poly(pos: Vector2, angle: float, local: PackedVector2Array, fill: Color, edge: Color, line: float,
		model_scale := 1.0) -> void:
	var points := PackedVector2Array()
	for vertex in local:
		points.append(pos + vertex.rotated(angle) * model_scale)
	draw_colored_polygon(points, fill)
	points.append(points[0])
	draw_polyline(points, edge, line * model_scale, true)


func _body(pos: Vector2, angle: float, color: Color, alpha: float, outline: bool, model_scale := 1.0) -> void:
	var edge := Color(INK if outline else color, alpha)
	var fill := Color(color.darkened(0.68), alpha)
	var core := PackedVector2Array([Vector2(376, 0), Vector2(155, -213), Vector2(-180, -222),
		Vector2(-340, 0), Vector2(-180, 222), Vector2(155, 213)])
	var wing := PackedVector2Array([Vector2(218, -224), Vector2(-55, -372), Vector2(-360, -354), Vector2(-217, -178)])
	var lower_wing := PackedVector2Array()
	for vertex in wing:
		lower_wing.append(Vector2(vertex.x, -vertex.y))
	_body_poly(pos, angle, core, fill, edge, 24.0, model_scale)
	_body_poly(pos, angle, wing, Color(color.darkened(0.48), alpha), edge, 20.0, model_scale)
	_body_poly(pos, angle, lower_wing, Color(color.darkened(0.48), alpha), edge, 20.0, model_scale)
	_body_poly(pos, angle, PackedVector2Array([Vector2(260, 0), Vector2(90, -83), Vector2(-105, 0), Vector2(90, 83)]),
		Color(color, alpha), Color(INK, alpha * 0.75), 13.0, model_scale)


func _seat_body(seat: int, pos: Vector2, angle: float, color: Color, alpha: float, outline: bool, model_scale := 1.0) -> void:
	if replay.engine_id != "overclock-m2" or replay.loadouts[seat].frame_id == "STD_FRAME":
		_body(pos, angle, color, alpha, outline, model_scale)
		return
	var light := replay.loadouts[seat].frame_id == "LIGHT_FRAME"
	var edge := Color(INK if outline else color, alpha)
	var hull := PackedVector2Array([Vector2(435, 0), Vector2(-88, -143), Vector2(-324, 0), Vector2(-88, 143)]) if light else PackedVector2Array([
		Vector2(310, -162), Vector2(310, 162), Vector2(-195, 247), Vector2(-340, 150), Vector2(-340, -150), Vector2(-195, -247)])
	_body_poly(pos, angle, hull, Color(color.darkened(0.62), alpha), edge, 28, model_scale)
	for sign_y in [-1, 1]:
		var y := float(sign_y)
		if light:
			var wing := PackedVector2Array([Vector2(122, 84 * y), Vector2(-378, 405 * y), Vector2(-230, 135 * y)])
			_body_poly(pos, angle, wing, Color(color.darkened(0.32), alpha), edge, 20, model_scale)
		else:
			for joint_x in [-218, 145]:
				var strut := PackedVector2Array([Vector2(joint_x + 80, 137 * y), Vector2(joint_x + 130, 345 * y),
					Vector2(joint_x - 100, 382 * y), Vector2(joint_x - 76, 179 * y)])
				_body_poly(pos, angle, strut, Color(color.darkened(0.40), alpha), edge, 23, model_scale)
	draw_circle(pos + Vector2.from_angle(angle) * 88 * model_scale, 72 * model_scale, Color(INK, alpha))


func _draw_pov(snap: Replay.Snapshot, positions: PackedVector2Array) -> void:
	if pov < 0:
		return
	var observer := snap.units[pov]
	if not observer.alive:
		return
	for subject in range(snap.units.size()):
		var ts := observer.seen_t if observer.target_seen.is_empty() else observer.target_seen[subject]
		if ts == snap.step:
			continue
		var historic := replay.snapshots[ts].units[subject]
		if historic.seat == pov or not historic.alive or not (historic.vis_mask & (1 << pov)):
			continue
		draw_dashed_line(historic.pos, positions[historic.seat], Color(FOCUS, 0.65), 24, 155, false, true)
		_seat_body(historic.seat, historic.pos - Vector2(70, 0), historic.aim.angle(), ALERT, 0.31, false)
		_seat_body(historic.seat, historic.pos + Vector2(45, 0), historic.aim.angle(), FOCUS, 0.66, false)
		for line in range(-2, 3):
			var y := line * 110.0
			draw_line(historic.pos + Vector2(-305, y), historic.pos + Vector2(305, y), Color(FOCUS, 0.4), 15)


func _draw_unit(unit: Replay.Unit, p: Vector2, step: int) -> void:
	var color: Color = TEAM[unit.seat]
	var angle := unit.aim.angle()
	var forward := Vector2.from_angle(angle)
	var side := Vector2(-forward.y, forward.x)
	var overloaded := unit.mode == "STAGGER"
	var kit: Replay.Loadout = replay.loadouts[unit.seat] if unit.seat < replay.loadouts.size() else null
	if unit.mode == "QB":
		for lag in range(3, 0, -1):
			var past := replay.snapshots[maxi(step - lag, 0)].units[unit.seat]
			if past.alive and past.pos.distance_squared_to(p) > 16000:
				_seat_body(unit.seat, past.pos, past.aim.angle(), color, (4.0 - lag) * 0.14, false)
	# Grounded drop shadow + ambient mech halo
	draw_circle(p + Vector2(60, 80), 400, Color(VOID, 0.44))
	draw_circle(p, 510, Color(color, 0.09), true, -1.0, true)
	draw_arc(p, 469, 0, TAU, 36, Color(color, 0.42), 15, true)
	# Chip-specific tactical reticle accents
	if kit != null and not overloaded:
		if kit.chip_id == "NEURAL_CHIP":
			var sweep := frame * 0.08 + unit.seat * 1.5
			draw_arc(p, 580, sweep, sweep + 1.1, 14, Color(FOCUS, 0.45), 14, true)
		elif kit.chip_id == "CQC_CHIP":
			draw_arc(p, 620, angle - 0.55, angle + 0.55, 14, Color(GOLD, 0.48), 16, true)
	if not overloaded:
		var sight_len := 1350.0 if (kit != null and kit.chip_id == "CQC_CHIP") else 1850.0
		draw_dashed_line(p + forward * 442, p + forward * sight_len, Color(color, 0.36), 18, 125, false, true)
	# Booster-specific jet exhaust plumes
	var speed := unit.velocity.length()
	if speed > 30.0:
		var plume_col := color
		var plume_mul := 1.0
		if kit != null and kit.booster_id == "QUICK_BOOSTER":
			plume_col = Color("#B8F6FF")
			plume_mul = 0.92 + 0.25 * sin(frame * 1.4)
		elif kit != null and kit.booster_id == "ASSAULT_BOOSTER":
			plume_col = GOLD
			plume_mul = 1.38
		for wing in [-1, 1]:
			var exhaust := p - forward * 290.0 + side * float(wing) * 175.0
			var plume := (260.0 + speed * 0.62) * plume_mul
			_body_poly(exhaust, angle, PackedVector2Array([Vector2(0, -102), Vector2(-plume, 0),
				Vector2(0, 102)]), Color(plume_col, 0.48), Color(plume_col, 0.72), 14)
			draw_line(exhaust, exhaust - forward * (plume * 0.58), Color(INK, 0.85), 28, true)
	# Stance Lock (M_CAST_LOCK) warning crosshairs + RAIL_BEAM crimson sniper laser telegraph
	if unit.mode == "CAST_LOCK":
		var charge := clampf(float(unit.ph) / 4.0, 0.15, 1.0)
		var ring_r := lerpf(760.0, 490.0, charge)
		draw_arc(p, ring_r, 0, TAU, 28, Color(ALERT, 0.35 + 0.45 * charge), 26, true)
		for k in range(4):
			var d := Vector2.from_angle(k * PI * 0.5 + PI * 0.25)
			draw_line(p + d * (ring_r - 90), p + d * (ring_r + 110), Color(GOLD, 0.8), 22, true)
		if kit != null and kit.slots.has("RAIL_BEAM"):
			draw_line(p + forward * 420, p + forward * 14000, Color(ALERT, 0.28 + 0.52 * charge), 18 + 18 * charge, true)
			draw_line(p + forward * 420, p + forward * 14000, Color(INK, 0.55 * charge), 8, true)
	if unit.attn < 60 and frame % 13 < 4:
		_seat_body(unit.seat, p + Vector2(-42, 24), angle, ALERT, 0.38, false)
		_seat_body(unit.seat, p + Vector2(46, -18), angle, FOCUS, 0.42, false)
	_seat_body(unit.seat, p, angle + (0.13 if overloaded else 0.0), color, 1.0, unit.qb_iframe)
	if unit.qb_iframe:
		draw_arc(p, 525, 0, TAU, 28, Color(INK, 0.85), 24, true)
	if unit.slow_t > 0:
		draw_arc(p, 495, 0, TAU, 9, Color("#A6DDFF", 0.85), 38, true)
	if unit.mode == "GUARD":
		_draw_guard(unit, p, angle)
	if unit.mode == "MELEE":
		_draw_blade(unit, p, angle)
	if overloaded:
		_draw_stagger(unit, p)
	elif unit.attn < 20:
		var corners := PackedVector2Array([Vector2(-530, -520), Vector2(530, -520), Vector2(530, 520), Vector2(-530, 520)])
		for i in range(4):
			draw_dashed_line(p + corners[i], p + corners[(i + 1) % 4], Color(ALERT, 0.45 + 0.30 * sin(frame * 0.62)), 26, 120)


func _draw_guard(unit: Replay.Unit, p: Vector2, angle: float) -> void:
	var alpha := 1.0 if unit.guard_t > 0 else 0.28
	var start := angle - PI / 3
	var finish := angle + PI / 3
	draw_arc(p, 1040, start, finish, 6, Color(FOCUS, alpha * 0.2), 145, true)
	draw_arc(p, 1000, start, finish, 6, Color(FOCUS, alpha), 34, true)
	for i in range(7):
		var edge := p + Vector2.from_angle(lerpf(start, finish, i / 6.0)) * 1000.0
		draw_arc(edge, 108, 0, TAU, 6, Color(FOCUS, alpha * 0.63), 16, true)


func _draw_blade(unit: Replay.Unit, p: Vector2, angle: float) -> void:
	var color: Color = TEAM[unit.seat]
	var forward := Vector2.from_angle(angle)
	if replay.engine_id == "overclock-m2":
		var kit := replay.loadouts[unit.seat]
		if kit.melee_id != "PULSE_BLADE":
			var pile := kit.melee_id == "PILE_BUNKER"
			var pre := (8 if pile else 5) - int(kit.booster_id == "ASSAULT_BOOSTER")
			var reach := 1300.0 if pile else 2500.0
			if unit.ph <= pre:
				var charge := clampf(float(unit.ph) / maxf(1.0, float(pre)), 0.12, 1.0)
				if pile:
					# Iconic AC6 Pile Bunker crimson execution kill-line + hydraulic charge core
					draw_line(p + forward * 350, p + forward * (reach + 350), Color(ALERT, 0.35 + 0.55 * charge), 26 + 30 * charge, true)
					draw_line(p + forward * 350, p + forward * (reach + 350), Color(INK, 0.8 * charge), 12, true)
					draw_circle(p + forward * 340, 120 + 130 * charge, Color(GOLD, 0.45 * charge))
					draw_arc(p + forward * 340, 260 * (1.2 - charge * 0.6), 0, TAU, 16, Color(ALERT, 0.85), 24, true)
				else:
					draw_arc(p, reach, angle - PI * 5 / 12, angle + PI * 5 / 12, 36, Color(color, 0.16 + 0.25 * charge), 32, true)
			elif unit.ph <= pre + 3:
				var alpha := 1.0 - float(unit.ph - pre - 1) / 3.0
				if pile:
					# Blinding armor-piercing blast cone
					_body_poly(p + forward * 250, angle, PackedVector2Array([
						Vector2(0, -140), Vector2(reach + 380, -340), Vector2(reach + 520, 0),
						Vector2(reach + 380, 340), Vector2(0, 140)]), Color(GOLD, alpha * 0.45), Color(ALERT, alpha * 0.9), 28)
					draw_line(p + forward * 220, p + forward * (reach + 450), Color(INK, alpha), 115 * alpha, true)
				else:
					draw_arc(p, reach, angle - PI * 5 / 12, angle + PI * 5 / 12, 42, Color(color, alpha * 0.36), 210, true)
					draw_arc(p, reach, angle - PI * 5 / 12, angle + PI * 5 / 12, 42, Color(color, alpha), 72, true)
					draw_arc(p, reach + 50, angle - PI * 5 / 12, angle + PI * 5 / 12, 42, Color(INK, alpha), 28, true)
			return
	var pb_pre := 6
	if replay.engine_id == "overclock-m2" and replay.loadouts[unit.seat].booster_id == "ASSAULT_BOOSTER":
		pb_pre = 5
	if unit.ph <= pb_pre:
		var charge := clampf(float(unit.ph) / float(pb_pre), 0.1, 1.0)
		var tip := p + Vector2.from_angle(angle - 1.4) * lerpf(390, 1080, charge)
		draw_line(p, tip, Color(color, 0.38), 155 * charge, true)
		draw_line(p, tip, Color(INK, charge), 44, true)
		draw_arc(p, 1780, angle - PI / 3, angle + PI / 3, 28, Color(color, 0.12 + charge * 0.22), 24, true)
	elif unit.ph <= pb_pre + 4:
		var alpha := 1.0 - float(unit.ph - pb_pre - 1) / 4.0
		draw_arc(p, 1510, angle - PI / 3, angle + PI / 3, 32, Color(color, alpha * 0.36), 245, true)
		draw_arc(p, 1580, angle - PI / 3, angle + PI / 3, 32, Color(color, alpha), 84, true)
		draw_arc(p, 1650, angle - PI / 3, angle + PI / 3, 32, Color(INK, alpha), 36, true)


func _draw_stagger(unit: Replay.Unit, p: Vector2) -> void:
	draw_arc(p, 610, -PI / 2, TAU - PI / 2, 36, Color(ALERT, 0.23), 39, true)
	draw_arc(p, 610, -PI / 2, -PI / 2 + TAU * unit.stagger_t / 24.0, 36, ALERT, 45, true)
	for i in range(3):
		var angle := i * TAU / 3 + ((frame * 97 + i * 61) % 137) / 137.0
		var direction := Vector2.from_angle(angle)
		var kink := Vector2(-direction.y, direction.x) * 127.0
		draw_polyline(PackedVector2Array([p + direction * 150, p + direction * 300 + kink,
			p + direction * 420 - kink * 0.3, p + direction * 540]), Color(GOLD, 0.82), 25, true)


func _draw_world_effects(effects: Array[Replay.Event]) -> void:
	for e in effects:
		var age := _age(e)
		var p := e.pos
		match e.code:
			1:
				if age < 5:
					var color: Color = TEAM[e.actor]
					draw_circle(p, 160 + age * 32, Color(color, 0.52 - age * 0.07), true, -1.0, true)
					draw_circle(p, 90, Color(INK, 1.0 - age * 0.16), true, -1.0, true)
			2:
				if age < 9:
					var axis := replay.snapshots[e.step].units[e.actor].aim.normalized()
					var side := Vector2(-axis.y, axis.x)
					var alpha := 1.0 - age / 9.0
					for jet in [-1, 1]:
						var nozzle := p - axis * 250 + side * float(jet) * 200
						_body_poly(nozzle, axis.angle(), PackedVector2Array([Vector2(160, 0),
							Vector2(-65, 225), Vector2(-1160 - age * 28, 0), Vector2(-65, -225)]),
							Color(TEAM[e.actor], alpha * 0.39), Color(TEAM[e.actor], alpha * 0.74), 25)
			3:
				_sparks(e, 9, 10, GOLD, 440.0)
				if e.source in ["BAZOOKA", "PROX_MINE"] and age < 14:
					var bp := float(age) / 14.0
					draw_circle(p, lerpf(320.0, 1500.0, bp), Color(GOLD, 0.30 * (1.0 - bp)))
					_ring(p, age, 14, 280, 1600, ALERT, 65)
					_ring(p, age, 10, 180, 1150, GOLD, 36)
			4:
				_sparks(e, 4, 10, INK, 370.0)
				var previous := replay.snapshots[e.step - 1].projectiles
				if age < 7 and previous.has(e.entity_id):
					var direction := previous[e.entity_id].velocity.normalized().rotated(PI * 0.67)
					var from := p + direction * age * 80.0
					draw_line(from, from + direction * 340.0, Color(INK, 0.92 - age / 8.0), 26, true)
			5:
				_sparks(e, 7, 11, FOCUS, 480.0)
				_ring(p, age, 11, 140, 740, FOCUS, 40)
			6:
				_sparks(e, 10, 14, FOCUS, 980.0)
				_ring(p, age, 14, 740, 1420, ALERT, 62)
				if age < 12:
					var sp := float(age) / 12.0
					for s_i in range(8):
						var sa := s_i * TAU / 8.0 + 0.25
						var shard_p := p + Vector2.from_angle(sa) * lerpf(420.0, 1250.0, sp)
						_body_poly(shard_p, sa + sp * 2.4, PackedVector2Array([
							Vector2(70, 0), Vector2(-30, -55), Vector2(-55, 45)]),
							Color(FOCUS, (1.0 - sp) * 0.85), Color(INK, (1.0 - sp) * 0.9), 14)
			7:
				_ring(p, age, 17, 570, 1880, ALERT, 84)
				_ring(p, age, 12, 475, 1320, GOLD, 42)
				_sparks(e, 14, 16, GOLD, 1080.0)
			8:
				_ring(p, age, 18, 460, 2150, ALERT, 92)
				_ring(p, age, 14, 340, 1620, GOLD, 48)
				_sparks(e, 18, 19, GOLD, 1300.0)
				if age < 10:
					var alpha := 1.0 - age / 10.0
					draw_circle(p, 520 * alpha, Color(INK, 0.55 * alpha))
					var rays := Vector2.from_angle(-0.43) * (920.0 + age * 46.0)
					draw_line(p - rays, p + rays, Color(GOLD, alpha), 68, true)
					draw_line(p - rays.orthogonal() * 0.68, p + rays.orthogonal() * 0.68, Color(INK, alpha), 48, true)
			9:
				_sparks(e, 8, 11, FOCUS, 680.0)
				_ring(p, age, 10, 120, 640, FOCUS, 36)
			10:
				var progress := _fall_progress(e)
				if progress < 1.0:
					var unit := replay.snapshots[e.step].units[e.target]
					var angle := unit.aim.angle() + 3.6 * progress
					_seat_body(e.target, _fall_position(e, progress), angle, TEAM[e.target], 1.0 - progress, false,
						lerpf(1.0, 0.2, progress))
			11:
				_sparks(e, 14, 22, TEAM[e.target], 1300.0)
				_ring(p, age, 22, 350, 1400, TEAM[e.target], 48)
			13:
				if e.source == "RAIL_BEAM" and age < 6:
					for origin in replay.snapshots[e.step].events:
						if origin.code == 1 and origin.entity_id == e.entity_id:
							var intensity := 1.0 - age / 6.0
							draw_line(origin.pos, p, Color(TEAM[e.actor], intensity * 0.55), 192, true)
							draw_line(origin.pos, p, Color(INK, intensity), 66, true)
							break
				elif e.source == "PHASE_ANCHOR" and age < 8:
					var start := replay.snapshots[e.step - 1].units[e.actor].pos
					draw_line(start, p, Color(FOCUS, 0.75 - age * 0.09), 48, true)
					_ring(p, age, 8, 230, 870, FOCUS, 40)


func _ring(p: Vector2, age: int, lifetime: int, start: float, finish: float, color: Color, width: float) -> void:
	if age >= lifetime:
		return
	var progress := float(age) / lifetime
	draw_arc(p, lerpf(start, finish, progress), 0, TAU, 48, Color(color, 0.95 * (1.0 - progress)),
		width * (1.0 - progress * 0.72), true)


func _sparks(e: Replay.Event, count: int, lifetime: int, color: Color, radius: float) -> void:
	var age := _age(e)
	if age >= lifetime:
		return
	var progress := float(age) / lifetime
	for i in range(count):
		var hash := posmod(e.step * 193 + e.code * 83 + i * 131, 317)
		var angle := i * TAU / count + hash / 380.0
		var ray := Vector2.from_angle(angle)
		var travel := lerpf(80, radius * (0.55 + hash / 627.0), progress)
		var start := e.pos + ray * travel
		var fin := start + ray * (radius * 0.28 * (1.0 - progress))
		draw_line(start, fin, Color(color, 0.94 * (1.0 - progress)), 26.0, true)
		if age < 3:
			draw_line(start, start.lerp(fin, 0.4), Color(INK, 1.0 - age / 3.0), 20.0, true)


func _draw_border() -> void:
	# Mask offscreen world geometry before composing overlays.
	draw_rect(Rect2(0, 0, LOGICAL_SIZE.x, arena_rect.position.y), BG)
	draw_rect(Rect2(0, arena_rect.end.y, LOGICAL_SIZE.x, LOGICAL_SIZE.y - arena_rect.end.y), BG)
	draw_rect(Rect2(0, arena_rect.position.y, arena_rect.position.x, arena_rect.size.y), BG)
	draw_rect(Rect2(arena_rect.end.x, arena_rect.position.y, LOGICAL_SIZE.x - arena_rect.end.x, arena_rect.size.y), BG)
	draw_rect(arena_rect, RULE, false, 1.0)
	for sign_x in [-1, 1]:
		for sign_y in [-1, 1]:
			var p := arena_rect.get_center() + arena_rect.size * 0.5 * Vector2(sign_x, sign_y)
			draw_line(p, p - Vector2(18 * sign_x, 0), MUTED, 2)
			draw_line(p, p - Vector2(0, 11 * sign_y), MUTED, 2)


func _draw_stagger_vignette(effects: Array[Replay.Event]) -> void:
	for event in effects:
		var age := _age(event)
		if event.code == 7 and age < 12:
			var alpha := 0.42 * (1.0 - age / 12.0)
			for inset in range(6):
				draw_rect(arena_rect.grow(-float(inset * 2)), Color(ALERT, alpha * (1.0 - inset / 6.0)), false, 2)
		elif event.code == 8 and age < 8:
			var alpha := 0.36 * (1.0 - age / 8.0)
			draw_rect(arena_rect, Color(GOLD, alpha * 0.22))
			for inset in range(5):
				draw_rect(arena_rect.grow(-float(inset * 2)), Color(GOLD if inset % 2 == 0 else INK, alpha * (1.0 - inset / 5.0)), false, 2)


func _draw_kill_feed(step: int) -> void:
	var items: Array[Dictionary] = []
	for s in range(maxi(0, step - 80), step + 1):
		for e in replay.snapshots[s].events:
			if e.code not in [6, 7, 8, 10, 11]:
				continue
			var age := _age(e)
			if age < 0 or age >= fps * 4:
				continue
			var text := ""
			var col := GOLD
			var tgt := ("P%d" % e.target) if e.target >= 0 else ""
			var act := ("P%d" % e.actor) if e.actor >= 0 else ""
			match e.code:
				6:
					text = "%s GUARD BREAK ▶ %s" % [act, tgt]
					col = ALERT
				7:
					text = "ACS OVERLOAD ▶ %s STAGGER" % tgt
					col = ALERT
				8:
					text = "%s DIRECT HIT -%d ▶ %s" % [act, e.damage, tgt]
					col = GOLD
				10:
					text = ("%s ▶ %s ABYSS KO" % [act, tgt]) if e.actor >= 0 else ("%s ABYSS KO" % tgt)
					col = ALERT
				11:
					text = ("%s SELF KO" % tgt) if e.actor == e.target else ("%s DESTROYED %s" % [act, tgt])
					col = TEAM[e.actor] if e.actor >= 0 else ALERT
			items.append({"text": text, "col": col, "alpha": clampf(float(fps * 4 - age) / 15.0, 0.0, 1.0)})
	if items.is_empty():
		return
	var shown := items.slice(maxi(0, items.size() - 3))
	for i in range(shown.size()):
		var item: Dictionary = shown[i]
		var w := font.get_string_size(String(item.text), HORIZONTAL_ALIGNMENT_LEFT, -1, 12).x + 22.0
		var pos := Vector2(arena_rect.end.x - w - 10.0, arena_rect.position.y + 10.0 + i * 24.0)
		var col: Color = item.col
		var alpha: float = item.alpha
		draw_rect(Rect2(pos, Vector2(w, 20.0)), Color(BG, 0.84 * alpha))
		draw_rect(Rect2(pos, Vector2(3.0, 20.0)), Color(col, alpha))
		_text(pos + Vector2(10.0, 14.0), String(item.text), 12, Color(col, alpha))


func _draw_intro_card() -> void:
	draw_rect(Rect2(Vector2.ZERO, LOGICAL_SIZE), BG)
	# Subtle cyber diagonal scanlines
	for sx in range(-720, 1280, 48):
		draw_line(Vector2(sx, 0), Vector2(sx + 320, 720), Color(FOCUS, 0.03), 1)
	var u := clampf(float(frame) / maxf(1.0, float(intro_frames)), 0.0, 1.0)
	var alpha := clampf(u * 4.5, 0.0, 1.0) * clampf((1.0 - u) * 5.0, 0.0, 1.0)
	draw_rect(Rect2(0, 64, 1280, 2), Color(FOCUS, 0.45 * alpha))
	draw_rect(Rect2(0, 654, 1280, 2), Color(FOCUS, 0.45 * alpha))
	var mode_tag := "4-CORE CRISIS FFA" if replay.seat_count == 4 else "1V1 NEURAL DUEL"
	_text(Vector2(0, 118), "OVERCLOCK CORE   //   %s" % mode_tag, 20, Color(FOCUS, alpha), 1280, HORIZONTAL_ALIGNMENT_CENTER)
	_text(Vector2(0, 152), "MAP: %s   ·   SEED %d" % [replay.map_id.to_upper(), replay.seed], 14, Color(MUTED, alpha), 1280, HORIZONTAL_ALIGNMENT_CENTER)
	var cols := 2
	var card_w := 536.0
	var card_h := 196.0 if replay.seat_count == 4 else 270.0
	for seat in range(replay.seat_count):
		var col_i := seat % cols
		var row_i := seat / cols
		var cx := 64.0 + col_i * 616.0
		var cy := (192.0 + row_i * 218.0) if replay.seat_count == 4 else 224.0
		var color: Color = TEAM[seat]
		var kit := replay.loadouts[seat]
		draw_rect(Rect2(cx, cy, card_w, card_h), Color(PANEL, 0.95 * alpha))
		draw_rect(Rect2(cx, cy, card_w, card_h), Color(color, 0.72 * alpha), false, 1.5)
		draw_rect(Rect2(cx, cy, 6, card_h), Color(color, alpha))
		_text(Vector2(cx + 22, cy + 40), "P%d   %s" % [seat, replay.player_names[seat]], 24, Color(color, alpha), card_w - 130)
		_text(Vector2(cx + 22, cy + 72), _hardware_caption(kit), 14, Color(INK, alpha), card_w - 130)
		_text(Vector2(cx + 22, cy + 98), "%s   /   %s   /   AP %d" % [
			kit.melee_id.replace("_", " "), _firmware_caption(kit), replay.max_ap[seat]], 13, Color(GOLD, alpha), card_w - 130)
		var sw := 74.0
		for i in range(kit.slots.size()):
			var sr := Rect2(cx + 22 + i * (sw + 6.0), cy + 124, sw, 28)
			draw_rect(sr, Color(BG, alpha))
			draw_rect(sr, Color(color, 0.65 * alpha), false, 1.0)
			_text(sr.position + Vector2(0, 19), Replay.SLOT_LABELS[kit.slots[i]], 13, Color(INK, alpha), sw, HORIZONTAL_ALIGNMENT_CENTER)
		# Live scaled mech silhouette preview inside each intro card
		var preview_center := Vector2(cx + card_w - 68.0, cy + (66.0 if replay.seat_count == 4 else 208.0))
		draw_circle(preview_center, 44.0, Color(color, 0.09 * alpha))
		draw_arc(preview_center, 42.0, frame * 0.04, frame * 0.04 + PI * 1.5, 20, Color(color, 0.45 * alpha), 1.5, true)
		_seat_body(seat, preview_center, -0.35 if col_i == 0 else (PI + 0.35), color, alpha, false, 0.075)
		if replay.seat_count == 2:
			_text(Vector2(cx + 22, cy + 216), "READY // FIRE-CONTROL ARMED", 12, Color(MUTED, alpha), 340)
	if replay.seat_count == 2:
		var vc := Vector2(640, 359)
		draw_circle(vc, 30.0, Color(BG, 0.95 * alpha))
		draw_arc(vc, 30.0, 0, TAU, 24, Color(GOLD, 0.85 * alpha), 2.0, true)
		_text(Vector2(610, 368), "VS", 24, Color(GOLD, alpha), 60, HORIZONTAL_ALIGNMENT_CENTER)
	_text(Vector2(0, 628), "INITIALIZING NEURAL FIRE-CONTROL LINK...", 13, Color(MUTED, alpha), 1280, HORIZONTAL_ALIGNMENT_CENTER)


func _draw_unit_labels(snap: Replay.Snapshot, camera: Camera, positions: PackedVector2Array) -> void:
	var scene := arena_rect.grow(-34)
	for unit in snap.units:
		if not unit.alive:
			continue
		var p := camera.screen(positions[unit.seat])
		var color: Color = TEAM[unit.seat]
		var tag := "P%d" % unit.seat
		var width := 36
		if unit.mode == "STAGGER":
			tag = "STAGGER  %.2fs" % (unit.stagger_t / 20.0)
			color = GOLD
			width = 138
		elif unit.attn < 20:
			tag = "P%d  CRITICAL" % unit.seat
			color = ALERT
			width = 102
		var y := p.y + 540 * camera.scale + 13
		if y > scene.end.y:
			y = p.y - 527 * camera.scale - 6
		var x := clampf(p.x - width * 0.5, scene.position.x - 12, scene.end.x - width + 12)
		draw_rect(Rect2(x, y - 14, width, 21), Color(BG, 0.91))
		draw_line(Vector2(x, y + 7), Vector2(x + width, y + 7), Color(color, 0.62), 1)
		_text(Vector2(x, y + 1), tag, 12, color, width, HORIZONTAL_ALIGNMENT_CENTER)


func _draw_event_labels(effects: Array[Replay.Event], camera: Camera) -> void:
	for e in effects:
		var age := _age(e)
		var p := camera.screen(e.pos)
		var label := ""
		var color := GOLD
		var size := 15
		var lifetime := 12
		match e.code:
			3:
				label = "-%d" % e.damage
			4:
				label = "RICOCHET"
				color = INK
			5:
				label = "BLOCK  +%d IMP" % e.impact
				color = FOCUS
			6:
				label = "GUARD BREAK"
				color = ALERT
				size = 18
				lifetime = 18
			7:
				# The live countdown under the affected body carries the STAGGER label.
				continue
			8:
				label = "DIRECT HIT  −%d" % e.damage
				size = 29
				lifetime = 26
			10:
				label = "ABYSS KO"
				color = ALERT
				lifetime = 22
			_:
				continue
		if age >= lifetime:
			continue
		var alpha := clampf(float(lifetime - age) / 6.0, 0, 1)
		var text_width := font.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, size).x + 20
		var x := clampf(p.x - text_width * 0.5, arena_rect.position.x + 12, arena_rect.end.x - 12 - text_width)
		var lift := 35.0 if size <= 18 else 62.0
		var y := clampf(p.y - lift - age * 1.1, arena_rect.position.y + size + 11, arena_rect.end.y - 75)
		draw_rect(Rect2(x, y - size + 1, text_width, size + 12), Color(BG, alpha * 0.86))
		draw_line(Vector2(x, y + 12), Vector2(x + text_width, y + 12), Color(color, alpha * 0.75), 1.5)
		_text(Vector2(x, y + 3), label, size, Color(color, alpha), text_width, HORIZONTAL_ALIGNMENT_CENTER)


func _text(pos: Vector2, label: String, size: int, color: Color = INK, width: float = -1,
		align: HorizontalAlignment = HORIZONTAL_ALIGNMENT_LEFT) -> void:
	draw_string(font, pos, label, align, width, size, color)


func _draw_hud(snap: Replay.Snapshot) -> void:
	var four := replay.seat_count == 4
	for unit in snap.units:
		var x := 24.0 if unit.seat % 2 == 0 else 856.0
		if replay.engine_id == "overclock-m2":
			var y := (8.0 if unit.seat < 2 else 568.0) if four else 20.0
			_draw_m2_pilot(unit, snap.step, Vector2(x, y))
		else:
			_draw_pilot(unit, snap.step, x)
	var title_x := 439
	var title_w := 402
	var clock := snap.step / 20.0
	var wave := "WAVE —" if snap.wave < 0 else "WAVE %d / 6" % (snap.wave + 1)
	_text(Vector2(title_x, 38), "OVERCLOCK CORE", 16, MUTED, title_w, HORIZONTAL_ALIGNMENT_CENTER)
	_text(Vector2(title_x, 83), "%05.2f" % clock, 42, INK, title_w, HORIZONTAL_ALIGNMENT_CENTER)
	_text(Vector2(title_x, 112), wave, 14, GOLD if snap.wave >= 0 else MUTED, title_w, HORIZONTAL_ALIGNMENT_CENTER)
	draw_line(Vector2(580, 129), Vector2(700, 129), RULE, 1)

	var view_label := "GLOBAL VIEW"
	if pov >= 0:
		view_label = "POV P%d   /   SEEN S%03d" % [pov, snap.units[pov].seen_t]
	var map_label := "TRIAL DECK 01" if replay.map_id == "arena_01_deck" else replay.map_id.replace("_", " ").to_upper()
	if four:
		_text(Vector2(431, 661), "%s   /   SEED %d" % [map_label, replay.seed], 12, MUTED, 418, HORIZONTAL_ALIGNMENT_CENTER)
		_text(Vector2(431, 684), "S%03d   /   %s" % [snap.step, view_label], 14, INK, 418, HORIZONTAL_ALIGNMENT_CENTER)
	else:
		_text(Vector2(24, 680), "%s   /   SEED %d" % [map_label, replay.seed], 13, MUTED, 425)
		_text(Vector2(454, 680), "S%03d   /   %s" % [snap.step, view_label], 13, INK, 372, HORIZONTAL_ALIGNMENT_CENTER)
	var next_wave := snap.wave + 1
	var remaining := replay.cfg.SHRINK_START + next_wave * replay.cfg.SHRINK_EVERY + 1 - snap.step
	var timer_label := "%d HZ SIM" % STEP_RATE
	var color := MUTED
	if next_wave < 6 and remaining <= 30:
		timer_label = "COLLAPSE IN %.2fs" % (remaining / 20.0)
		color = GOLD
	if four:
		if snap.step < replay.snapshots.size() - 1:
			_text(Vector2(431, 625), timer_label, 13, color, 418, HORIZONTAL_ALIGNMENT_CENTER)
	else:
		_text(Vector2(966, 680), timer_label, 13, color, 290, HORIZONTAL_ALIGNMENT_RIGHT)
	draw_rect(Rect2(24, 696, 1232, 2), RULE)
	var progress := float(snap.step) / maxf(1, float(replay.snapshots.size() - 1))
	draw_rect(Rect2(24, 696, 1232 * progress, 2), Color(FOCUS, 0.70))

	if snap.step == replay.snapshots.size() - 1:
		_draw_terminal(snap)


func _fit_label(label: String, size: int, width: float) -> String:
	if font.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, size).x <= width:
		return label
	while label.length() > 0:
		label = label.left(label.length() - 1)
		if font.get_string_size(label + "…", HORIZONTAL_ALIGNMENT_LEFT, -1, size).x <= width:
			return label + "…"
	return ""


func _draw_m2_pilot(unit: Replay.Unit, step: int, p: Vector2) -> void:
	var color: Color = TEAM[unit.seat]
	var kit := replay.loadouts[unit.seat]
	var ink := INK if unit.alive else MUTED
	var acs := FOCUS if unit.attn >= 80 else (GOLD if unit.attn >= 40 else ALERT)
	var card_border := ALERT if (unit.mode == "STAGGER" or (unit.alive and unit.attn < 20)) else RULE
	draw_rect(Rect2(p, Vector2(400, 124)), PANEL)
	draw_rect(Rect2(p, Vector2(400, 124)), card_border, false, 1.5 if card_border == ALERT else 1.0)
	draw_rect(Rect2(p, Vector2(3, 124)), color)
	_text(p + Vector2(13, 23), "P%d" % unit.seat, 16, color)
	_text(p + Vector2(45, 23), _fit_label(replay.player_names[unit.seat], 18, 208), 18, ink)
	var status := "OUT" if not unit.alive else ("LAG +%.2fs" % ((step - unit.seen_t) / 20.0))
	_text(p + Vector2(267, 23), status, 13, acs if unit.alive else ALERT, 119, HORIZONTAL_ALIGNMENT_RIGHT)
	_text(p + Vector2(13, 45), "AP %d/%d" % [unit.ap, replay.max_ap[unit.seat]], 12, ink)
	_text(p + Vector2(204, 45), "ACS %d" % unit.attn, 12, acs)
	var ap_bar := Rect2(p + Vector2(96, 35), Vector2(94, 8))
	var acs_bar := Rect2(p + Vector2(280, 35), Vector2(106, 8))
	draw_rect(ap_bar, Color("#253345"))
	draw_rect(acs_bar, Color("#253345"))
	var trail_frame := maxi(intro_frames, frame - ceili(fps * 0.25))
	var trail_step := maxi(0, display_steps[trail_frame])
	var ap_trail := replay.snapshots[trail_step].units[unit.seat].ap
	if ap_trail > unit.ap:
		draw_rect(Rect2(ap_bar.position, Vector2(ap_bar.size.x * ap_trail / float(replay.max_ap[unit.seat]), 8)), Color(INK, 0.72))
	draw_rect(Rect2(ap_bar.position, Vector2(ap_bar.size.x * unit.ap / float(replay.max_ap[unit.seat]), 8)), color)
	draw_rect(Rect2(acs_bar.position, Vector2(acs_bar.size.x * unit.attn / 100.0, 8)), acs)
	for tick in range(1, 5):
		var tx := acs_bar.position.x + acs_bar.size.x * tick / 5.0
		draw_rect(Rect2(tx, acs_bar.position.y - 1, 1, 10), PANEL)
	var slot_width := 57.0
	var recharge := 18.0
	if kit.os_ids.has("KV_COMPRESS"):
		recharge = 14.0 if unit.target_seen.is_empty() else 17.0
	for i in range(kit.slots.size()):
		var rect := Rect2(p + Vector2(13 + 62 * i, 54), Vector2(slot_width, 22))
		var active := i == unit.pc and unit.alive
		draw_rect(rect, Color(color, 0.14) if active else BG)
		if unit.rech_cd:
			draw_rect(Rect2(rect.position, Vector2(rect.size.x * clampf(unit.rech_cd / recharge, 0, 1), 22)), Color(color, 0.18))
		draw_rect(rect, INK if active else RULE, false, 1)
		_text(rect.position + Vector2(0, 16), Replay.SLOT_LABELS[kit.slots[i]], 12, ink if active else MUTED, slot_width, HORIZONTAL_ALIGNMENT_CENTER)
	_text(p + Vector2(13, 96), _hardware_caption(kit), 13, ink)
	var weapons := kit.melee_id.replace("_", " ") + "   /   " + _firmware_caption(kit)
	_text(p + Vector2(13, 116), _fit_label(weapons, 12, 374), 12, MUTED)


func _draw_pilot(unit: Replay.Unit, step: int, x: float) -> void:
	var color: Color = TEAM[unit.seat]
	var loadout := replay.loadouts[unit.seat]
	var attention_color := FOCUS
	if unit.attn < 40:
		attention_color = ALERT
	elif unit.attn < 80:
		attention_color = GOLD
	draw_rect(Rect2(x, 20, 400, 130), PANEL)
	draw_rect(Rect2(x, 20, 400, 130), RULE, false, 1)
	draw_rect(Rect2(x, 20, 3, 130), color)
	draw_rect(Rect2(x + 13, 30, 34, 23), Color(color, 0.12))
	_text(Vector2(x + 13, 47), "P%d" % unit.seat, 13, color, 34, HORIZONTAL_ALIGNMENT_CENTER)
	_text(Vector2(x + 58, 48), replay.player_names[unit.seat], 22, INK, 222)
	var lag := (step - unit.seen_t) / 20.0
	var lag_label := "LAG +%.2fs" % lag
	_text(Vector2(x + 286, 47), lag_label, 14, attention_color if lag > 0 else MUTED, 100, HORIZONTAL_ALIGNMENT_RIGHT)
	_text(Vector2(x + 14, 73), "AP", 12, color, 35)
	_text(Vector2(x + 14, 98), "ACS", 12, attention_color, 35)
	var meter := Rect2(x + 51, 62, 287, 13)
	draw_rect(meter, Color("#253345"))
	var max_ap := float(replay.max_ap[unit.seat])
	var trail_frame := maxi(intro_frames, frame - ceili(fps * 0.25))
	var ap_trail := replay.snapshots[maxi(0, display_steps[trail_frame])].units[unit.seat].ap
	if ap_trail > unit.ap:
		draw_rect(Rect2(meter.position, Vector2(meter.size.x * ap_trail / max_ap, meter.size.y)), Color(INK, 0.65))
	draw_rect(Rect2(meter.position, Vector2(meter.size.x * unit.ap / max_ap, meter.size.y)), color)
	meter = Rect2(x + 51, 88, 287, 8)
	draw_rect(meter, Color("#253345"))
	draw_rect(Rect2(meter.position, Vector2(meter.size.x * unit.attn / 100.0, meter.size.y)), attention_color)
	for tick in range(1, 5):
		var tx := meter.position.x + meter.size.x * tick / 5.0
		draw_rect(Rect2(tx, meter.position.y - 2, 1, meter.size.y + 4), PANEL)
	_text(Vector2(x + 349, 74), "%d" % unit.ap, 17, INK, 37, HORIZONTAL_ALIGNMENT_RIGHT)
	_text(Vector2(x + 349, 99), "%d" % unit.attn, 15, attention_color, 37, HORIZONTAL_ALIGNMENT_RIGHT)
	for slot in range(loadout.slots.size()):
		var rect := Rect2(x + 14 + 35 * slot, 107, 29, 20)
		var active := slot == unit.pc and unit.alive
		draw_rect(rect, Color(color, 0.15) if active else Color("#1B2836"))
		draw_rect(rect, INK if active else RULE, false, 1)
		draw_line(rect.position + Vector2(6, 10), rect.position + Vector2(23, 10), color if active else MUTED, 2)
		draw_line(rect.position + Vector2(10, 10), rect.position + Vector2(8, 14), color if active else MUTED, 2)
		draw_line(rect.position + Vector2(16, 10), rect.position + Vector2(13, 14), color if active else MUTED, 2)
		if unit.rech_cd > 0:
			draw_rect(Rect2(rect.position, Vector2(rect.size.x * (unit.rech_cd / 18.0), rect.size.y)), Color(INK, 0.27))
	var action := loadout.melee_id.replace("_", " ") if unit.rech_cd == 0 else "RECHARGE"
	_text(Vector2(x + 125, 121), action, 12, MUTED)
	if not unit.alive:
		_text(Vector2(x + 278, 121), "OUT", 12, ALERT, 108, HORIZONTAL_ALIGNMENT_RIGHT)
	elif unit.mode == "STAGGER":
		_text(Vector2(x + 278, 121), "STAGGER", 12, ALERT, 108, HORIZONTAL_ALIGNMENT_RIGHT)
	elif unit.attn < 20:
		_text(Vector2(x + 278, 121), "CRITICAL", 12, ALERT, 108, HORIZONTAL_ALIGNMENT_RIGHT)
	_draw_hardware(loadout, x)


func _draw_hardware(loadout: Replay.Loadout, x: float) -> void:
	draw_line(Vector2(x + 14, 131), Vector2(x + 386, 131), RULE, 1)
	_text(Vector2(x + 14, 145), _hardware_caption(loadout), 12, INK, 286)
	for i in range(loadout.os_ids.size()):
		var p := Vector2(x + 310 + 11 * i, 141)
		var socket_color := RULE if loadout.os_ids[i] == "NONE" else FOCUS
		draw_colored_polygon(PackedVector2Array([p + Vector2(0, -4), p + Vector2(4, 0),
			p + Vector2(0, 4), p + Vector2(-4, 0)]), socket_color)
	_text(Vector2(x + 330, 145), _firmware_caption(loadout), 11, MUTED, 56, HORIZONTAL_ALIGNMENT_RIGHT)


func _hardware_caption(loadout: Replay.Loadout) -> String:
	return " / ".join([loadout.frame_id, loadout.booster_id, loadout.chip_id]).replace("_", " ")


func _firmware_caption(loadout: Replay.Loadout) -> String:
	var active_os := PackedStringArray()
	for id in loadout.os_ids:
		if id != "NONE":
			active_os.append(id.replace("_", " "))
	return "OS NONE" if active_os.is_empty() else "OS " + " / ".join(active_os)


func _draw_terminal(snap: Replay.Snapshot) -> void:
	var winner := replay.winner
	var accent := INK if winner < 0 else Color(TEAM[winner])
	var result := "DRAW" if winner < 0 else replay.player_names[winner] + "  WINS"
	var reason: String = {
		"HP_KO": "ARMOR KO", "ABYSS": "ABYSS KO", "DOUBLE_KO": "DOUBLE KO",
		"TIME": "TIME LIMIT", "FORFEIT": "FORFEIT",
	}[replay.reason]
	var box := Rect2(431, 568, 418, 77) if replay.seat_count == 4 else Rect2(356, 557, 568, 77)
	draw_rect(box, Color(BG, 0.95))
	draw_rect(box, RULE, false, 1)
	draw_rect(Rect2(box.position.x, box.position.y, box.size.x, 2), accent)
	_text(box.position + Vector2(8, 39), _fit_label(result, 27, box.size.x - 16), 27, accent, box.size.x - 16, HORIZONTAL_ALIGNMENT_CENTER)
	_text(box.position + Vector2(8, 63), "%s   /   S%03d" % [reason, snap.step],
		13, MUTED, box.size.x - 16, HORIZONTAL_ALIGNMENT_CENTER)
