extends Node2D
# 根据文件头分流超频核心 M1/M2 和原型回放。
# 出片：godot --path viewer --write-movie out.avi --fixed-fps 30 --resolution 1280x720 -- <回放>

const M1Replay := preload("res://m1_replay.gd")
const M1View := preload("res://m1_view.gd")
const M4View3D := preload("res://m4_view3d.gd")
const M4Timeline := preload("res://m4_timeline.gd")
const STEPS_PER_SEC := 20.0
const FPS := 30.0
const ZOOM := 2.6          # 镜头放大倍数（跟随两人中点）

var delegated := false

var cfg := {}
var names: Array = []
var states: Array = []
var events: Array = []
var end_step := 0
var winner := -9
var frame := 0
var done := false

var field_w := 24000.0
var field_h := 16000.0
var base_vs := 1.0         # 整场铺满时的缩放

const COL_BG := Color(0.055, 0.065, 0.095)
const COL_FIELD := Color(0.125, 0.155, 0.20)
const COL_ZONE := Color(0.45, 0.75, 1.0, 0.55)
const COL_P0 := Color(0.40, 0.85, 1.00)
const COL_P1 := Color(1.00, 0.58, 0.30)


func _ready() -> void:
	var args := OS.get_cmdline_user_args()
	var path := "res://replay.txt"
	if args.size() > 0:
		path = args[0]
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		_fail("Cannot open replay " + path)
		return
	var header := file.get_line().rstrip("\r")
	file.close()
	match header:
		"SPELL-ARENA 1":
			set_process(false)
			_open_overclock(path, args.slice(1))
			return
		"ARENA-REPLAY 1":
			_load(path)
			if args.has("--validate") and not states.is_empty():
				print("ARENA-REPLAY 1 OK")
				get_tree().quit()
				return
		_:
			_fail("Unsupported replay header " + header)
			return
	_fit()
	queue_redraw()

func _fail(message: String) -> void:
	push_error(message)
	get_tree().quit(1)


func _open_overclock(path: String, args: PackedStringArray) -> void:
	delegated = true
	var pov := -1
	var fps := 30
	var audit := false
	var validate := false
	var intro := false
	var use_3d := false
	var vox_hold := 2
	var shot := "broadcast"
	var subject := -1
	var start_frame := 0
	var frame_count := 0
	var i := 0
	while i < args.size():
		match args[i]:
			"--audit":
				audit = true
			"--validate":
				validate = true
			"--intro":
				intro = true
			"--3d":
				use_3d = true
			"--shot":
				if i + 1 == args.size() or args[i + 1] not in M4Timeline.SHOTS:
					_fail("Expected --shot to name " + ", ".join(M4Timeline.SHOTS))
					return
				shot = args[i + 1]
				i += 1
			"--fps", "--pov", "--vox-hold", "--subject", "--start-frame", "--frame-count":
				if i + 1 == args.size() or not args[i + 1].is_valid_int():
					_fail("Expected an integer after " + args[i])
					return
				var value := int(args[i + 1])
				match args[i]:
					"--fps": fps = value
					"--vox-hold": vox_hold = clampi(value, 1, 4)
					"--pov", "--subject":
						if value < 0 or value > 3:
							_fail("Expected %s to name a seat from 0 to 3" % args[i])
							return
						if args[i] == "--pov": pov = value
						else: subject = value
					"--start-frame", "--frame-count":
						if value < 0:
							_fail("Expected a non-negative frame number after " + args[i])
							return
						if args[i] == "--start-frame": start_frame = value
						else: frame_count = value
				i += 1
			_:
				_fail("Unknown replay option " + args[i])
				return
		i += 1
	if fps < 20 or fps > 120:
		_fail("Expected --fps between 20 and 120")
		return
	if not use_3d and (shot != "broadcast" or subject >= 0 or start_frame > 0 or frame_count > 0):
		_fail("Alternate shots and frame windows require --3d")
		return
	if (shot in M4Timeline.SUBJECT_SHOTS) != (subject >= 0):
		_fail("Use --subject with --shot follow or --shot first-person")
		return
	var replay := M1Replay.new()
	if not replay.read(path):
		_fail(replay.error)
		return
	if pov >= replay.seat_count:
		_fail("POV seat is outside this replay")
		return
	if subject >= replay.seat_count:
		_fail("Camera subject is outside this replay")
		return
	var intro_cnt := ceili(fps * 1.5) if intro else 0
	if use_3d:
		var player3d := M4View3D.new()
		player3d.setup(replay, fps, pov, intro_cnt, vox_hold, shot, subject, start_frame, frame_count)
		if start_frame >= player3d.capture_end:
			player3d.free()
			_fail("Capture starts after the end of the replay")
			return
		if audit:
			player3d.print_audit()
		if validate:
			print("SPELL-ARENA 1 3D OK: %d snapshots, %d frames, END %d %d %s" % [
				replay.snapshots.size(), player3d.timeline.frames.size(),
				replay.snapshots.size() - 1, replay.winner, replay.reason])
			player3d.free()
			get_tree().quit()
			return
		add_child(player3d)
		return
	var player := M1View.new()
	player.setup(replay, fps, pov, intro_cnt)
	if audit:
		player.print_audit()
	if validate:
		print("SPELL-ARENA 1 OK: %d snapshots, END %d %d %s" % [
			replay.snapshots.size(), replay.snapshots.size() - 1, replay.winner, replay.reason])
		player.free()
		get_tree().quit()
		return
	add_child(player)


func _short_name(p: String) -> String:
	var s := p.replace("\\", "/")
	var parts := s.split("/")
	var n := p
	if parts.size() > 0:
		n = parts[parts.size() - 1]
	if n.ends_with(".exe"):
		n = n.substr(0, n.length() - 4)
	return n


func _ints(ps: PackedStringArray) -> PackedInt32Array:
	var out := PackedInt32Array()
	for k in range(ps.size()):
		out.append(int(ps[k]))
	return out


func _load(path: String) -> void:
	var f := FileAccess.open(path, FileAccess.READ)
	if f == null:
		push_error("打不开回放: " + path)
		get_tree().quit(1)
		return
	while not f.eof_reached():
		var line := f.get_line().strip_edges()
		if line.is_empty():
			continue
		var p := line.split(" ", false)
		match String(p[0]):
			"CFG":
				for kv in p.slice(1):
					var a := String(kv).split("=")
					if a.size() == 2:
						cfg[a[0]] = int(a[1])
				field_w = float(cfg.get("W", 24000))
				field_h = float(cfg.get("H", 16000))
			"PLAYER":
				names.append(_short_name(String(p[2])) if p.size() > 2 else "p" + String(p[1]))
			"S":
				states.append(_ints(p.slice(1)))
			"E":
				events.append(_ints(p.slice(1)))
			"END":
				end_step = int(p[1])
				winner = int(p[2])
	f.close()
	if states.is_empty():
		push_error("回放里没有状态行")
		get_tree().quit(1)


func _fit() -> void:
	var win := get_viewport_rect().size
	var margin := 40.0
	base_vs = min((win.x - margin * 2.0) / field_w, (win.y - margin * 2.0) / field_h)


func _process(_delta: float) -> void:
	if done:
		return
	frame += 1
	var t := frame / FPS
	if t >= float(end_step) / STEPS_PER_SEC + 0.8:
		done = true
		get_tree().quit()
		return
	queue_redraw()


func _draw() -> void:
	if delegated:
		return
	var win := get_viewport_rect().size
	draw_rect(Rect2(Vector2.ZERO, win), COL_BG)
	if states.is_empty():
		return
	var sf := (frame / FPS) * STEPS_PER_SEC
	var i0 := clampi(int(floor(sf)), 0, states.size() - 1)
	var i1 := clampi(i0 + 1, 0, states.size() - 1)
	var a0: PackedInt32Array = states[i0]
	var a1: PackedInt32Array = states[i1]
	var frac: float = sf - floorf(sf)

	var x0: float = lerpf(float(a0[1]), float(a1[1]), frac)
	var y0: float = lerpf(float(a0[2]), float(a1[2]), frac)
	var x1: float = lerpf(float(a0[6]), float(a1[6]), frac)
	var y1: float = lerpf(float(a0[7]), float(a1[7]), frac)
	var hp0 := int(a0[3])
	var hp1 := int(a0[8])
	var m0 := int(a0[4])
	var m1 := int(a0[9])
	var zx0 := float(a0[11])
	var zy0 := float(a0[12])
	var zw := float(a0[13]) - float(a0[11])
	var zh := float(a0[14]) - float(a0[12])

	# ---- 跟随镜头 ----
	var sc := base_vs * ZOOM
	var center := Vector2((x0 + x1) * 0.5, (y0 + y1) * 0.5)
	var org := win * 0.5 - center * sc
	# 镜头不许露出场地外（场地始终铺满屏幕）
	org.x = clampf(org.x, win.x - field_w * sc, 0.0)
	org.y = clampf(org.y, win.y - field_h * sc, 0.0)

	# ---- 场地（毫米坐标）----
	draw_set_transform(org, 0.0, Vector2(sc, sc))
	var body_r := float(cfg.get("BODY_R", 400))
	var reach := float(cfg.get("ATK_REACH", 1200))

	draw_rect(Rect2(0, 0, field_w, field_h), COL_FIELD)
	var grid := 1000.0
	var gx := 0.0
	while gx <= field_w:
		draw_line(Vector2(gx, 0), Vector2(gx, field_h), Color(1, 1, 1, 0.05), 12)
		gx += grid
	var gy := 0.0
	while gy <= field_h:
		draw_line(Vector2(0, gy), Vector2(field_w, gy), Color(1, 1, 1, 0.05), 12)
		gy += grid
	draw_rect(Rect2(zx0, zy0, zw, zh), Color(0.4, 0.8, 1.0, 0.07))
	draw_rect(Rect2(zx0, zy0, zw, zh), COL_ZONE, false, 70.0)

	# ---- 角色 ----
	var p0 := Vector2(x0, y0)
	var p1 := Vector2(x1, y1)
	var vr := body_r * 0.95         # 视觉半径 ≈ 判定半径，两人刚好贴住不重叠
	if m0 == 2:
		var ang0 := (p1 - p0).angle()
		draw_arc(p0, reach * 1.15, ang0 - deg_to_rad(60), ang0 + deg_to_rad(60),
				28, Color(COL_P0.r, COL_P0.g, COL_P0.b, 0.30), 120.0)
	if m1 == 2:
		var ang1 := (p0 - p1).angle()
		draw_arc(p1, reach * 1.15, ang1 - deg_to_rad(60), ang1 + deg_to_rad(60),
				28, Color(COL_P1.r, COL_P1.g, COL_P1.b, 0.30), 120.0)
	draw_circle(p0, vr, COL_P0 if hp0 > 0 else Color(COL_P0.r, COL_P0.g, COL_P0.b, 0.22))
	draw_circle(p1, vr, COL_P1 if hp1 > 0 else Color(COL_P1.r, COL_P1.g, COL_P1.b, 0.22))
	draw_circle(p0, vr * 0.62, Color(0.05, 0.05, 0.08))
	draw_circle(p1, vr * 0.62, Color(0.05, 0.05, 0.08))
	# 朝向小三角
	draw_line(p0, p0 + (p1 - p0).normalized() * vr * 1.5, Color(COL_P0.r, COL_P0.g, COL_P0.b, 0.8), 40.0)
	draw_line(p1, p1 + (p0 - p1).normalized() * vr * 1.5, Color(COL_P1.r, COL_P1.g, COL_P1.b, 0.8), 40.0)

	draw_set_transform(Vector2.ZERO, 0.0, Vector2.ONE)

	# ---- 屏幕空间 ----
	var font := ThemeDB.fallback_font
	var t_now := int(a0[0])
	var max_hp := int(cfg.get("HP", 3))
	# 顶部 HUD：左上 p0、右上 p1（不再跟着头像跑，避免重叠）
	for i in range(2):
		var hp := hp0 if i == 0 else hp1
		var col := COL_P0 if i == 0 else COL_P1
		var nm: String = String(names[i]) if i < names.size() else ("p%d" % i)
		var base_x := (win.x - 200.0) if i == 1 else 30.0
		draw_rect(Rect2(base_x - 10, 16, 180, 56), Color(0, 0, 0, 0.35))
		draw_string(font, Vector2(base_x, 44), nm, HORIZONTAL_ALIGNMENT_LEFT, 170, 24, col)
		for k in range(max_hp):
			draw_rect(Rect2(base_x + k * 24.0, 52, 18, 8),
					col if k < hp else Color(1, 1, 1, 0.18))

	for e in events:
		if int(e[1]) == 3 and abs(int(e[0]) - t_now) <= 3:
			var fade: float = 1.0 - float(abs(int(e[0]) - t_now)) / 4.0
			var pos := org + Vector2(float(e[4]), float(e[5])) * sc
			draw_circle(pos, 30.0 * fade + 10.0, Color(1, 1, 0.7, 0.9 * fade))
			draw_arc(pos, 46.0 * fade + 12.0, 0.0, TAU, 28, Color(1, 0.9, 0.5, fade), 5.0)

	if float(frame) / FPS >= float(end_step) / STEPS_PER_SEC - 0.1:
		var msg := "DRAW"
		if winner == 0:
			msg = String(names[0] if names.size() > 0 else "P0") + "  WINS"
		elif winner == 1:
			msg = String(names[1] if names.size() > 1 else "P1") + "  WINS"
		draw_rect(Rect2(0, win.y * 0.42, win.x, 100), Color(0, 0, 0, 0.62))
		draw_string(font, Vector2(0, win.y * 0.42 + 66), msg,
				HORIZONTAL_ALIGNMENT_CENTER, win.x, 46, Color(1, 1, 1))
