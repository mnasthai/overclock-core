extends Control
## Screen-space graphics for the 3D broadcast. All positions below are in artwork pixels.

const Replay := preload("res://m1_replay.gd")
const Timeline := preload("res://m4_timeline.gd")
const Mech := preload("res://m4_mech_rig.gd")
const Pilots := preload("res://m4_pilot_liveries.gd")
const CANVAS := Vector2(1280, 720)
const INK := Color("#11162b")
const PANEL := Color("#11182cee")
const PAPER := Color("#f2f5f1")
const SILVER := Color("#b3c5da")
const TRACK := Color("#38445e")
const ICE := Color("#8ee0df")
const AMBER := Color("#ffce76")
const ALERT := Color("#ff756d")

const FRAME_NAME := {"STD_FRAME": "均衡基座", "LIGHT_FRAME": "蒸馏轻体", "HEAVY_FRAME": "千亿重装"}
const BOOSTER_NAME := {"STD_BOOSTER": "Flash模组", "QUICK_BOOSTER": "Pro模组", "ASSAULT_BOOSTER": "Ultra模组"}
const CHIP_NAME := {"CQC_CHIP": "局部聚焦芯", "NEURAL_CHIP": "长上下文芯"}
const MELEE_NAME := {"PULSE_BLADE": "截断光刃", "PILE_BUNKER": "硬写注入", "LASER_WHIP": "神经长鞭"}
const PRIMARY_NAME := {"RAIL_BEAM": "高能贯通", "MISSILE": "追踪微导", "BAZOOKA": "梯度重炮", "GRAV_WELL": "注意力黑洞", "SHOTGUN_PELLET": "散射词元"}
const MAP_NAME := {
	"arena_01_deck": "镜面机库",
	"arena_02_abyss_deck": "断桥平台",
	"arena_03_radar_fog": "噪点迷宫",
	"arena_04_broken_ring": "碎环浮岛",
	"arena_05_cross_bunker": "十字地堡",
	"arena_06_meltdown_pit": "极速塌陷反应堆",
}
const S01_PLAYER_NAME := {
	"astra": "Astra", "sol": "Sol", "neon": "Neon", "carbon": "Carbon",
	"glm": "GLM", "kimi": "Kimi", "deepseek": "DeepSeek", "doubao": "豆包",
	"gemini 4 neon": "Neon", "gemini 4 carbon": "Carbon",
}
const REASON_NAME := {"HP_KO": "核心被毁", "ABYSS": "OOM!", "DOUBLE_KO": "同归于尽", "TIME": "算力判定", "FORFEIT": "裁判判负"}
const MODE_NAME := {"STAGGER": "注意力崩盘", "MELEE": "处决", "GUARD": "安全护栏", "CAST_LOCK": "深度思考", "QB": "闪避", "CANCEL_RECOVERY": "断路收势"}
const OS_LABEL := {
	"FIRE_CONTROL": "火控调度", "CIRCUIT_BREAKER": "紧急断路", "RETURN_BEACON": "回程信标",
	"PARRY_REPLY": "招架反击", "RECON_BEACON": "侦察信标", "CAST_CHARGE": "重载蓄力",
	"FIRE_RELOAD": "主动重装",
	"PARRY_READY": "反击就绪", "VAMP_SIPHON": "算力虹吸", "BUCKLER_EX": "精准格挡",
	"EMERGENCY_COOL": "紧急降温", "ASSAULT_ARMOR": "过载反震", "RETURN_RECALL": "信标回程"
}
const PORTRAIT_FILES := {"LIGHT_FRAME": "light", "STD_FRAME": "std", "HEAVY_FRAME": "heavy"}
const VISOR_CENTERS := {"LIGHT_FRAME": Vector2(0.40,0.66), "STD_FRAME": Vector2(0.44,0.59), "HEAVY_FRAME": Vector2(0.42,0.56)}

var replay: Replay
var timeline: Timeline
var camera: Camera3D
var film_frame := 0
var first_person_active := false
var first_person_matchup := ""
var bold := SystemFont.new()
var regular := SystemFont.new()
var numbers := SystemFont.new()
var kits := PackedStringArray()
var portraits: Dictionary[String, Texture2D] = {}
var portrait_keys := PackedStringArray()
var display_names := PackedStringArray()
var pilot_duel := false
var cut_ins: Dictionary[int, Replay.Event] = {}
var occupied: Array[Rect2] = []
var canvas_origin := Vector2.ZERO
var canvas_scale := 1.0


func setup(data: Replay, film: Timeline, lens: Camera3D) -> void:
	replay = data
	timeline = film
	camera = lens
	for name in replay.player_names:
		display_names.append(S01_PLAYER_NAME.get(name.strip_edges().to_lower(), name))
	if timeline.shot == Timeline.FIRST_PERSON:
		var lineup := " vs ".join(display_names) if replay.seat_count == 2 \
			else "四人混战 · %s" % " / ".join(display_names)
		first_person_matchup = "%s · %s" % [MAP_NAME.get(replay.map_id, replay.map_id), lineup]
	var families := PackedStringArray(["Microsoft YaHei UI", "Microsoft YaHei", "Noto Sans SC", "SimHei"])
	bold.font_names = families
	bold.font_weight = 750
	regular.font_names = families
	regular.font_weight = 500
	numbers.font_names = PackedStringArray(["Bahnschrift", "Arial", "DejaVu Sans"])
	numbers.font_weight = 690
	for seat in range(replay.seat_count):
		var kit := replay.loadouts[seat]
		var pilot := Pilots.for_player(replay.player_names[seat])
		var key := kit.frame_id if pilot.is_empty() else pilot
		portrait_keys.append(key)
		if not portraits.has(key):
			var filename: String = PORTRAIT_FILES.get(key, key)
			portraits[key] = load("res://assets/portraits/%s.png" % filename)
		var parts := PackedStringArray([FRAME_NAME[kit.frame_id], BOOSTER_NAME[kit.booster_id]])
		if CHIP_NAME.has(kit.chip_id):
			parts.append(CHIP_NAME[kit.chip_id])
		parts.append(MELEE_NAME[kit.melee_id])
		for os_id in kit.os_ids:
			if os_id in ["FIRE_CONTROL", "CIRCUIT_BREAKER", "RETURN_BEACON", "PARRY_REPLY", "RECON_BEACON"]:
				parts.insert(0, OS_LABEL[os_id])
		for module in PRIMARY_NAME:
			if kit.slots.has(module):
				parts.append(PRIMARY_NAME[module])
				break
		kits.append(" / ".join(parts))
	pilot_duel = replay.seat_count == 2 and not PORTRAIT_FILES.has(portrait_keys[0]) and not PORTRAIT_FILES.has(portrait_keys[1])
	var last_cut := -2 * timeline.fps
	for snap in replay.snapshots:
		var first := timeline.step_first_frame[snap.step]
		if first < last_cut + timeline.fps:
			continue
		var direct: Replay.Event
		for ev in snap.events:
			if ev.code == 8 and ev.actor >= 0 and (direct == null or ev.damage > direct.damage):
				direct = ev
		if direct != null:
			for f in range(first, mini(timeline.frames.size(), first + ceili(timeline.fps * 0.56))):
				cut_ins[f] = direct
			last_cut = first
	texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR_WITH_MIPMAPS
	mouse_filter = Control.MOUSE_FILTER_IGNORE


func _draw() -> void:
	var sample := timeline.frames[film_frame]
	var snap := replay.snapshots[sample.step]
	var screen := get_viewport_rect().size
	canvas_scale = minf(screen.x / CANVAS.x, screen.y / CANVAS.y)
	canvas_origin = (screen - CANVAS * canvas_scale) * 0.5
	draw_set_transform(canvas_origin, 0.0, Vector2.ONE * canvas_scale)
	var next_wave := snap.wave + 1
	var steps_left := float(replay.cfg.SHRINK_START + next_wave * replay.cfg.SHRINK_EVERY) - sample.gt
	var warning := next_wave < 6 and steps_left >= 0.0 and steps_left <= 34.0
	var alive := 0
	var stagger := false
	for unit in snap.units:
		alive += int(unit.alive)
		stagger = stagger or (unit.alive and unit.mode == "STAGGER")

	if first_person_active:
		_pilot_card(Rect2(20.0, 14.0, 390.0, 84.0), timeline.subject, snap, false)
		_clock(sample, snap, alive, warning)
		var phase := "第一视角" if snap.units[timeline.subject].alive else "第一视角 · 已出局"
		_draw_first_person_caption(phase, false)
		_draw_reticle()
		return

	if not sample.is_intro:
		_world_callouts(sample, snap)
	if (stagger or warning) and not sample.is_outro and not sample.is_intro:
		var a := 0.38 + 0.18 * sin(sample.gt * 0.8)
		for x: float in [0.0, CANVAS.x]:
			var dx := 1.0 if x == 0.0 else -1.0
			for y: float in [0.0, CANVAS.y]:
				var dy := 1.0 if y == 0.0 else -1.0
				draw_polyline(PackedVector2Array([Vector2(x, y + dy * 42), Vector2(x, y), Vector2(x + dx * 90, y)]), Color(ALERT, a), 4.0)
	var compact := replay.seat_count == 4
	for seat in range(replay.seat_count):
		var x: float = [20.0, 870.0][seat] if not compact else [16.0, 276.0, 752.0, 1012.0][seat]
		_pilot_card(Rect2(x, 14.0, 390.0 if not compact else 252.0, 84.0 if not compact else 67.0), seat, snap, compact)
	_clock(sample, snap, alive, warning)
	if not sample.is_outro and cut_ins.has(film_frame):
		_direct_cut_in(cut_ins[film_frame], snap)
	if sample.is_intro:
		var progress := clampf(1.0 + sample.gt / Timeline.INTRO_STEPS, 0.0, 1.0)
		var opacity := smoothstep(0.0, 0.16, progress) * (1.0 - smoothstep(0.82, 1.0, progress))
		var subtitle := "战场 · 算力六波收缩" if compact else "%s   对阵   %s" % [display_names[0], display_names[1]]
		if pilot_duel and timeline.shot != Timeline.FIRST_PERSON:
			_duel_lineup(opacity)
		else:
			_lower_third("战场", "《超频核心》 · 四方混战" if compact else "《超频核心》 · 单挑", subtitle, ICE, opacity, range(replay.seat_count))
	elif sample.is_outro:
		var last := replay.snapshots.size() - 1
		var opacity := smoothstep(0.0, 7.0, sample.gt - last)
		var win := replay.winner
		var detail := "对局 %.1f 秒" % (float(last) / Timeline.STEP_RATE)
		if win < 0:
			detail = "%s   /   %s" % [REASON_NAME.get(replay.reason, replay.reason), detail]
		_lower_third("对决胜者" if win >= 0 else "对决结果", display_names[win] if win >= 0 else "平局", detail, Mech.seat_color(win) if win >= 0 else AMBER, opacity, [win] if win >= 0 else [])
	if timeline.shot == Timeline.FIRST_PERSON:
		var phase := "已出局 · 转播"
		if sample.is_intro:
			phase = "入场"
		elif sample.is_outro:
			phase = "结算 · 平局" if replay.winner < 0 else \
				("结算 · 胜利" if replay.winner == timeline.subject else "结算 · 战败")
		_draw_first_person_caption(phase, true)


func _draw_first_person_caption(phase: String, align_right: bool) -> void:
	var title := "%s · %s" % [display_names[timeline.subject], phase]
	var accent := Mech.seat_color(timeline.subject)
	var text_width := maxf(bold.get_string_size(title, HORIZONTAL_ALIGNMENT_LEFT, -1, 22).x,
		regular.get_string_size(first_person_matchup, HORIZONTAL_ALIGNMENT_LEFT, -1, 17).x)
	var width := minf(570.0, text_width + 32.0)
	var label := Rect2(CANVAS.x - width - 22.0 if align_right else 22.0, 632.0, width, 66.0)
	_plate(label, PANEL, 8.0)
	draw_line(label.position + Vector2(8.0, 0.0), Vector2(label.end.x, label.position.y), accent, 2.0)
	draw_string(bold, label.position + Vector2(15.0, 28.0), _fit(title, bold, 22, label.size.x - 30.0),
		HORIZONTAL_ALIGNMENT_LEFT, -1, 22, PAPER)
	draw_string(regular, label.position + Vector2(15.0, 51.0), _fit(first_person_matchup, regular, 17, label.size.x - 30.0),
		HORIZONTAL_ALIGNMENT_LEFT, -1, 17, SILVER)


func _draw_reticle() -> void:
	var center := CANVAS * 0.5
	for axis: Vector2 in [Vector2.LEFT, Vector2.RIGHT, Vector2.UP, Vector2.DOWN]:
		var start := center + axis * 6.0
		var end := center + axis * 12.0
		draw_line(start, end, INK, 3.0, true)
		draw_line(start, end, PAPER, 1.5, true)


func _plate(rect: Rect2, fill: Color, cut: float) -> void:
	var a := rect.position
	var b := rect.end
	draw_colored_polygon(PackedVector2Array([a + Vector2(cut, 0), Vector2(b.x, a.y), Vector2(b.x, b.y - cut),
		b - Vector2(cut, 0), Vector2(a.x, b.y), a + Vector2(0, cut)]), fill)


func _fit(value: String, face: Font, px: int, width: float) -> String:
	if face.get_string_size(value, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x <= width:
		return value
	var length := value.length()
	while length > 0:
		length -= 1
		var result := value.left(length) + "…"
		if face.get_string_size(result, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x <= width:
			return result
	return ""


func _pilot_card(rect: Rect2, seat: int, snap: Replay.Snapshot, compact: bool) -> void:
	var u := snap.units[seat]
	var accent := Mech.seat_color(seat) if u.alive else Color("#71819a")
	var a := rect.position
	var width := rect.size.x
	_plate(rect, PANEL if u.alive else Color("#12182bdc"), 9.0)
	draw_line(a + Vector2(9, 0), a + Vector2(width, 0), Color(accent, 0.68), 1.5)
	draw_line(a + Vector2(1, 10), a + Vector2(1, rect.size.y - 2), accent, 3.0)
	_portrait(Rect2(a + Vector2(6, 8), Vector2(40, 47)), seat, 1.0 if u.alive else 0.53, false, seat < replay.seat_count / 2, u.alive)
	var left := a.x + 51.0
	var right := rect.end.x - 12.0
	var title_y := a.y + 22.0
	var ending := timeline.frames[film_frame].is_outro
	var badge := str(MODE_NAME.get(u.mode, "")) if u.alive else "已下线"
	if u.mode == "QB" and u.qb_stage == 2:
		badge = "二段闪避"
	if ending and u.alive:
		badge = "胜者" if replay.winner == seat else ""
	var badge_width := 0.0 if badge.is_empty() else regular.get_string_size(badge, HORIZONTAL_ALIGNMENT_LEFT, -1, 12).x + 10.0
	var name_px := 16 if compact else 19
	draw_string(bold, Vector2(left, title_y), _fit(display_names[seat], bold, name_px, right - left - badge_width - 3), HORIZONTAL_ALIGNMENT_LEFT, -1, name_px, PAPER if u.alive else SILVER)
	if not badge.is_empty():
		var state_color := AMBER if ending else (ALERT if u.mode == "STAGGER" else (AMBER if u.mode in ["CAST_LOCK", "MELEE"] else ICE))
		draw_string(regular, Vector2(right - badge_width, title_y - 1), badge, HORIZONTAL_ALIGNMENT_RIGHT, badge_width, 12, state_color if u.alive else SILVER)
	var max_ap := maxi(1, replay.max_ap[seat])
	var ghost := u.ap
	var shown_step := maxi(0, floori(timeline.frames[film_frame].gt))
	for k in range(maxi(0, shown_step - 5), snap.step):
		ghost = maxi(ghost, replay.snapshots[k].units[seat].ap)
	var base := a.y + 39.0
	_meter(Vector2(left, base), right, "核心", "%d/%d" % [u.ap, max_ap], float(u.ap) / max_ap, float(ghost) / max_ap, accent if u.ap > max_ap * 0.28 else ALERT, false)
	var text := "%d" % u.attn
	var delay := float(snap.step - u.seen_t) / Timeline.STEP_RATE
	if delay > 0.0 and u.alive and not ending:
		text += "  +%.1fs" % delay
	_meter(Vector2(left, base + 17.0), right, "注意力", text, u.attn * 0.01, 0.0, ALERT if u.mode == "STAGGER" else (AMBER if u.attn < 30 else ICE), true)
	if not compact:
		draw_string(regular, Vector2(left, a.y + 75), _fit(kits[seat], regular, 12, right - left), HORIZONTAL_ALIGNMENT_LEFT, -1, 12, SILVER)


func _meter(at: Vector2, right: float, label: String, value: String, frac: float, ghost: float, accent: Color, thin: bool) -> void:
	var gauge := Rect2(at.x + 41.0, at.y - (5.0 if thin else 7.0), right - at.x - 101.0, 3.0 if thin else 6.0)
	draw_string(regular, at, label, HORIZONTAL_ALIGNMENT_LEFT, -1, 11, SILVER)
	draw_rect(gauge, TRACK)
	if ghost > frac:
		draw_rect(Rect2(gauge.position, Vector2(gauge.size.x * ghost, gauge.size.y)), PAPER)
	if frac > 0.0:
		draw_rect(Rect2(gauge.position, Vector2(gauge.size.x * clampf(frac, 0.0, 1.0), gauge.size.y)), accent)
	if not thin:
		for tick in [0.25, 0.50, 0.75]:
			var x := gauge.position.x + gauge.size.x * float(tick)
			draw_line(Vector2(x, gauge.position.y), Vector2(x - 1.5, gauge.end.y), Color(INK, 0.9), 1.4)
	draw_string(numbers, Vector2(gauge.end.x + 3.0, at.y + 1), value, HORIZONTAL_ALIGNMENT_RIGHT, right - gauge.end.x - 3.0, 13, PAPER)


func _clock(sample: Timeline.FrameSample, snap: Replay.Snapshot, alive: int, warning: bool) -> void:
	var rect := Rect2(550, 14, 180, 59)
	var state := "算力场稳定"
	var accent := ICE
	if sample.is_intro:
		state = "空降部署"
	elif sample.is_outro:
		state = "对决结束"
	elif warning:
		state = "算力不足预警 · 第 %d 波" % (snap.wave + 2)
		accent = ALERT
	elif snap.wave >= 0:
		state = "算力不足 · 第 %d/6 波" % (snap.wave + 1)
	elif sample.is_hold:
		state = {6:"击穿！", 7:"注意力崩盘", 8:"直击定格"}.get(sample.hold_code, "交战定格")
		accent = AMBER
	elif sample.slow_factor < 0.72:
		state = "终结慢镜"
		accent = AMBER
	_plate(rect, PANEL, 10.0)
	draw_line(rect.position + Vector2(11, 0), Vector2(rect.end.x, rect.position.y), Color(SILVER, 0.52), 1.0)
	draw_line(Vector2(626, rect.end.y), Vector2(654, rect.end.y), accent, 2.0)
	var seconds := clampf(sample.gt, 0.0, replay.snapshots.size() - 1) / Timeline.STEP_RATE
	draw_string(numbers, rect.position + Vector2(0, 29), "%02d:%04.1f" % [int(seconds) / 60, fmod(seconds, 60.0)], HORIZONTAL_ALIGNMENT_CENTER, rect.size.x, 27, PAPER)
	draw_string(regular, rect.position + Vector2(0, 48), state, HORIZONTAL_ALIGNMENT_CENTER, rect.size.x, 12, accent)


func _lower_third(label: String, headline: String, detail: String, accent: Color, opacity: float, seats: Array) -> void:
	if opacity <= 0.01:
		return
	headline = _fit(headline, bold, 31, 475.0)
	detail = _fit(detail, regular, 15, 535.0)
	var width := clampf(maxf(bold.get_string_size(headline, HORIZONTAL_ALIGNMENT_LEFT, -1, 31).x, regular.get_string_size(detail, HORIZONTAL_ALIGNMENT_LEFT, -1, 15).x) + 50.0, 226.0, 590.0)
	var rect := Rect2(28.0 - 18.0 * (1.0 - opacity), 591.0, width, 100.0)
	var a := rect.position
	_plate(Rect2(a + Vector2(5, 5), rect.size), Color(INK, 0.52 * opacity), 16.0)
	_plate(rect, Color(INK, 0.96 * opacity), 16.0)
	draw_line(a + Vector2(16, 0), a + Vector2(width, 0), Color(accent, opacity), 2.0)
	draw_colored_polygon(PackedVector2Array([a + Vector2(16,0), a + Vector2(104,0), a + Vector2(94,22), a + Vector2(2,22), a + Vector2(2,14)]), Color(accent, opacity))
	draw_string(bold, a + Vector2(21,16), label, HORIZONTAL_ALIGNMENT_LEFT, -1, 14, Color(INK, opacity))
	draw_string(bold, a + Vector2(19,58), headline, HORIZONTAL_ALIGNMENT_LEFT, -1, 31, Color(PAPER, opacity))
	draw_string(regular, a + Vector2(21,83), detail, HORIZONTAL_ALIGNMENT_LEFT, -1, 15, Color(SILVER, opacity))
	var panel_width := 143.0 if seats.size() == 1 else (99.0 if seats.size() == 2 else 75.0)
	for i in range(seats.size()):
		var r := Rect2(a + Vector2(width - 8.0 + i * (panel_width - 5.0), 0.0), Vector2(panel_width, rect.size.y))
		_portrait(r, int(seats[i]), opacity, false, seats.size() == 2 and i == 0)


func _duel_lineup(opacity: float) -> void:
	if opacity < 0.01:
		return
	for seat in range(2):
		var label: String = S01_PLAYER_NAME.get(replay.player_names[seat].strip_edges().to_lower(),
			Pilots.display_name(portrait_keys[seat]))
		var name_width := bold.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, 34).x
		var width := clampf(ceilf(name_width) + 181.0, 340.0, 498.0)
		var usable_width := width - 181.0
		var name_px := 34 if name_width <= usable_width else maxi(18, floori(34.0 * usable_width / name_width))
		var accent := Mech.seat_color(seat)
		var shift := (1.0 - opacity) * 38.0
		var x := 28.0 - shift if seat == 0 else CANVAS.x - 28.0 - width + shift
		var panel := Rect2(x, 543, width, 137)
		_plate(panel, Color(INK, 0.93 * opacity), 15.0)
		var port_x := x if seat == 0 else x + width - 148.0
		_portrait(Rect2(port_x, 526, 148, 154), seat, opacity, false, false)
		var tx := x + 153.0 if seat == 0 else x + 18.0
		var baseline := 594.0
		draw_line(Vector2(tx, baseline - 25), Vector2(tx + 32, baseline - 25), Color(accent, opacity), 3.0)
		draw_string(numbers, Vector2(tx, baseline), "P%d" % seat, HORIZONTAL_ALIGNMENT_LEFT, -1, 16, Color(accent, opacity))
		draw_string(bold, Vector2(tx, baseline + 38), _fit(label, bold, name_px, usable_width), HORIZONTAL_ALIGNMENT_LEFT, -1, name_px, Color(PAPER, opacity))
		draw_string(regular, Vector2(tx + 1, baseline + 62), MELEE_NAME[replay.loadouts[seat].melee_id], HORIZONTAL_ALIGNMENT_LEFT, -1, 16, Color(SILVER, opacity))


func _portrait(rect: Rect2, seat: int, opacity: float, eyes: bool, flip: bool, online := true) -> void:
	var key := portrait_keys[seat]
	var custom := not PORTRAIT_FILES.has(key)
	var texture := portraits[key]
	var paint := Mech.seat_color(seat) if online else SILVER
	var a := rect.position
	var b := rect.end
	var cut := minf(21.0, rect.size.x * 0.15)
	var pts := PackedVector2Array([a + Vector2(cut,0), Vector2(b.x,a.y), b - Vector2(cut,0), Vector2(a.x,b.y)])
	draw_colored_polygon(pts, Color(Color("#303955") if custom else INK, opacity))
	var uv_extent := Vector2(0.89, 0.0)
	uv_extent.y = minf(0.97, uv_extent.x * rect.size.y / rect.size.x * texture.get_width() / texture.get_height())
	if eyes:
		uv_extent *= 0.67
	elif custom:
		# Fit the complete crest in wide result panels; transparent margins reveal the backing plate.
		uv_extent = Vector2(1.0, 1.0)
		if rect.size.x > rect.size.y:
			uv_extent.x = rect.size.x / rect.size.y
		else:
			uv_extent.y = rect.size.y / rect.size.x
	var uv_center := Vector2(0.50, 0.50 if custom else 0.51)
	if eyes:
		uv_center = Pilots.visor_center(key) if custom else VISOR_CENTERS[key]
	var uvs := PackedVector2Array()
	for p in pts:
		var normalized := (p - a) / rect.size - Vector2(0.5,0.5)
		if flip and not custom:
			normalized.x *= -1
		uvs.append(uv_center + normalized * uv_extent)
	var tint := (Color.WHITE if online else SILVER) if custom else paint.lerp(PAPER, 0.60)
	draw_polygon(pts, PackedColorArray([Color(tint, opacity)]), uvs, texture)
	draw_line(pts[0], pts[3], Color(INK, opacity), 3.0, true)
	draw_line(pts[2], pts[3], Color(paint, opacity), 3.0)


func _direct_cut_in(ev: Replay.Event, snap: Replay.Snapshot) -> void:
	var age := float(film_frame - timeline.step_first_frame[ev.step]) / timeline.fps
	var opacity := smoothstep(0.0, 0.075, age) * (1.0 - smoothstep(0.36, 0.56, age))
	if opacity <= 0.01:
		return
	# Keep the centre lane clear and withdraw the cut-in if live action reaches its corner.
	var left := ev.pos.x >= replay.cfg.W * 0.5
	var rect := Rect2(28.0 if left else 1030.0, 568.0, 222.0, 78.0)
	for unit in snap.units:
		if unit.alive:
			var p := Vector3(unit.pos.x * 0.001, 1.0, unit.pos.y * 0.001)
			var screen_pos := _project(p)
			opacity *= smoothstep(34.0, 82.0, screen_pos.distance_to(screen_pos.clamp(rect.position, rect.end + Vector2(0,32))))
	if opacity <= 0.01:
		return
	rect.position.x += (-1.0 if left else 1.0) * 23.0 * (1.0 - opacity)
	_plate(Rect2(rect.position + Vector2(3,4),rect.size), Color(INK, opacity), 8.0)
	_portrait(rect, ev.actor, opacity, true, left)
	var accent := Mech.seat_color(ev.actor)
	var tag := Rect2(rect.position.x + 4.0, rect.end.y + 2.0, rect.size.x - 22.0, 25.0)
	_plate(tag, Color(INK, opacity * 0.95), 6.0)
	var name := _fit(display_names[ev.actor], bold, 14, tag.size.x - 83)
	draw_string(bold, tag.position + Vector2(9,17), name, HORIZONTAL_ALIGNMENT_LEFT, -1, 14, Color(PAPER, opacity))
	draw_string(bold, tag.position + Vector2(0,17), "超频直击", HORIZONTAL_ALIGNMENT_RIGHT, tag.size.x-9, 14, Color(accent, opacity))


func _project(point: Vector3) -> Vector2:
	return (camera.unproject_position(point) - canvas_origin) / canvas_scale


func _world_callouts(sample: Timeline.FrameSample, snap: Replay.Snapshot) -> void:
	occupied.clear()
	if cut_ins.has(film_frame):
		_impact_ink(cut_ins[film_frame])
	var next := replay.snapshots[mini(sample.step + 1, replay.snapshots.size() - 1)]
	for unit in snap.units:
		if not unit.alive or unit.mode != "STAGGER" or sample.is_outro:
			continue
		var pos := unit.pos.lerp(next.units[unit.seat].pos, sample.frac) * 0.001
		var point := Vector3(pos.x, 0.95, pos.y)
		if camera.is_position_behind(point):
			continue
		var center := _project(point)
		var radius := clampf(center.distance_to(_project(point + camera.global_basis.x * 0.85)), 18, 48)
		var color := Color(ALERT, 0.78 + 0.18 * sin(sample.gt * 0.7))
		for arm in range(4):
			var axis := Vector2.RIGHT.rotated(arm * PI * 0.5)
			var normal := axis.orthogonal()
			var tip := center + axis * (radius + 4.0)
			draw_polyline(PackedVector2Array([tip - axis * 6 + normal * 5, tip, tip - axis * 6 - normal * 5]), color, 2.0, true)
		var label := "注意力崩盘  %.1fs" % (float(unit.stagger_t) / Timeline.STEP_RATE)
		_callout(center - Vector2(0, radius + 10), label, ALERT, 14, 1.0)

	# One event caption per target. The decisive hit wins over small damage from the same volley.
	var chosen := {}
	for step in range(maxi(0, snap.step - 13), snap.step + 1):
		for ev in replay.snapshots[step].events:
			# Repeated cost savings and private scan fixes are telemetry, not combat captions.
			if ev.code == 14 and ev.source in ["KV_COMPRESS", "RECON_CONTACT"]:
				continue
			var rank := int({3: 1, 4: 1, 5: 2, 6: 3, 8: 5, 10: 6, 11: 4, 14: 2}.get(ev.code, 0))
			if rank == 0 or (ev.code == 3 and ev.damage < 18) or sample.gt - ev.step >= 13.0:
				continue
			var key := ev.actor if ev.code == 14 else (ev.target if ev.target >= 0 else -1 - ev.entity_id)
			if not chosen.has(key) or rank >= int(chosen[key][0]):
				chosen[key] = [rank, ev]
	for item: Array in chosen.values():
		var ev: Replay.Event = item[1]
		var age := sample.gt - ev.step
		var alpha := 1.0 - smoothstep(6.0, 13.0, age)
		var point := Vector3(ev.pos.x * 0.001, 2.25 + 0.045 * age, ev.pos.y * 0.001)
		if camera.is_position_behind(point):
			continue
		var label := ""
		var col := AMBER
		var px := 15
		match ev.code:
			14:
				label = str(OS_LABEL.get(ev.source, ev.source))
				if ev.source == "RETURN_RECALL" and ev.aux == 0:
					label = "回程失败"
			3: label = "−%d" % ev.damage
			4:
				label = "衰减"
				col = SILVER
			5, 6:
				label = "击穿！" if ev.code == 6 else "护栏拦截"
				col = ICE
			8:
				label = "超频直击   −%d" % ev.damage
				px = 19
			10, 11:
				label = "OOM!" if ev.code == 10 else "关机"
				col = ALERT
				px = 18
		_callout(_project(point), label, col, px, alpha)


func _impact_ink(ev: Replay.Event) -> void:
	var age := float(film_frame - timeline.step_first_frame[ev.step]) / timeline.fps
	if age >= 0.14:
		return
	var point := Vector3(ev.pos.x * 0.001, 0.98, ev.pos.y * 0.001)
	if camera.is_position_behind(point):
		return
	var center := _project(point)
	var radius := clampf(center.distance_to(_project(point + camera.global_basis.x)), 24, 47)
	var ink := 1.0 - smoothstep(0.025, 0.14, age)
	var directions := [1.33,0.36,0.95,0.48,1.12,0.38,0.76,0.45]
	for layer in range(3):
		var poly := PackedVector2Array()
		var size_factor: float = [1.0,0.81,0.52][layer]
		for i in range(8):
			var theta := -0.29 + i * PI / 4.0
			poly.append(center + Vector2.from_angle(theta) * radius * float(directions[i]) * size_factor * (1.0 + age * 1.6))
			poly.append(center + Vector2.from_angle(theta + PI / 8.0) * radius * 0.13 * size_factor)
		var tone: Color = [INK, AMBER, PAPER][layer]
		draw_colored_polygon(poly, Color(tone, ink))
	for i in [0,2,4,6]:
		var ray := Vector2.from_angle(-0.29 + i * PI / 4.0)
		var at := center + ray * radius * (float(directions[i]) * 1.10 + 0.1 + age * 3.4)
		draw_line(at, at + ray * (7.0 + 0.20 * radius), Color(AMBER, ink), 1.8, true)


func _callout(anchor: Vector2, label: String, col: Color, px: int, alpha: float) -> void:
	if alpha < 0.03 or not Rect2(-50,-30,1380,800).has_point(anchor):
		return
	var dims := Vector2(bold.get_string_size(label, HORIZONTAL_ALIGNMENT_LEFT, -1, px).x + 18.0, px + 10.0)
	var loc := Vector2(clampf(anchor.x - dims.x * 0.5, 12.0, CANVAS.x - dims.x - 12.0), anchor.y - dims.y)
	var min_y := 106.0 if replay.seat_count == 2 else 89.0
	var safe := Rect2(10, min_y, CANVAS.x - 20, CANVAS.y - min_y - 10)
	for offset: Vector2 in [Vector2.ZERO, Vector2(0,-dims.y-3), Vector2(dims.x*0.72,0), Vector2(-dims.x*0.72,0), Vector2(0,dims.y+8)]:
		var rect := Rect2(loc + offset, dims)
		rect.position = rect.position.clamp(safe.position, safe.end - dims)
		var clear := true
		for used in occupied:
			if rect.grow(2).intersects(used):
				clear = false
				break
		if not clear:
			continue
		occupied.append(rect)
		var base := anchor.clamp(rect.position, rect.end)
		if base.distance_to(anchor) > 3.0:
			draw_line(base, anchor, Color(col, alpha * 0.62), 1.25, true)
		_plate(rect, Color(INK, alpha * 0.94), 5.0)
		draw_line(rect.position + Vector2(5, 0), Vector2(rect.end.x, rect.position.y), Color(col, alpha), 1.6)
		draw_string(bold, rect.position + Vector2(9, px + 2), label, HORIZONTAL_ALIGNMENT_LEFT, -1, px, Color(col, alpha))
		return
