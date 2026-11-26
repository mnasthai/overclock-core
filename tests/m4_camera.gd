extends SceneTree
## Run with Godot --headless --path viewer --script ../tests/m4_camera.gd
## Optional trailing replay paths replace the three production fixtures.

const Replay := preload("res://m1_replay.gd")
const Timeline := preload("res://m4_timeline.gd")
const FIXTURES := [
	"results/m3-demo-season/replays/r4/r4_m3_s0_sw.txt",
	"results/m3-demo-season/replays/r6/r6_honor_s0_rot2.txt",
	"replays/m1-fall.txt",
]

var failures := 0
var checked_frames := 0
var checked_poses := 0


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	var paths := OS.get_cmdline_user_args()
	if paths.is_empty():
		for source: String in FIXTURES:
			paths.append(ProjectSettings.globalize_path("res://../" + source))
	var viewport := SubViewport.new()
	root.add_child(viewport)
	var camera := Camera3D.new()
	viewport.add_child(camera)
	camera.current = true
	for path in paths:
		var data := Replay.new()
		if not data.read(path):
			_fail(path + ": " + data.error)
			continue
		for size: Vector2i in [Vector2i(1280, 720), Vector2i(960, 720), Vector2i(1680, 720)]:
			viewport.size = size
			var rate := 30 if size.x == 1280 else (20 if size.x == 960 else 60)
			var timeline := Timeline.new()
			timeline.setup(data, rate, ceili(1.5 * float(rate)), 2)
			_check_shot(timeline, camera, size, path.get_file())
	if failures == 0:
		print("M4 camera OK: %d frames, %d framed poses." % [checked_frames, checked_poses])
	quit(0 if failures == 0 else 1)


func _check_shot(timeline: Timeline, camera: Camera3D, size: Vector2i, label: String) -> void:
	var data := timeline.replay
	var prev_eye := Vector3.ZERO
	var prev_back := Vector3.ZERO
	var peak_speed := 0.0
	var peak_turn := 0.0
	var aspect := float(size.x) / float(size.y)
	var aspect_str := "%s %dx%d/%d" % [label, size.x, size.y, timeline.fps]
	var last := data.snapshots.size() - 1
	var trace: Array[Dictionary] = []
	for i in range(timeline.frames.size()):
		var shot := timeline.compute_camera(i, aspect)
		var eye: Vector3 = shot.eye
		var target: Vector3 = shot.target
		var back := (eye - target).normalized()
		camera.fov = shot.fov
		camera.look_at_from_position(eye, target, Vector3.UP)
		if i > 0:
			peak_speed = maxf(peak_speed, eye.distance_to(prev_eye) * float(timeline.fps))
			peak_turn = maxf(peak_turn, rad_to_deg(back.angle_to(prev_back)) * float(timeline.fps))
		prev_eye = eye
		prev_back = back
		trace.append(shot)
		var frame := timeline.frames[i]
		var outro_age := (frame.gt - float(last)) / Timeline.STEP_RATE
		for seat in range(data.seat_count):
			var pose := timeline.eval_pose(seat, i)
			if not pose.visible:
				continue
			var alive := data.snapshots[frame.step].units[seat].alive
			var witnessed_fall := pose.falling and pose.fallen_t <= 0.4
			if frame.is_outro:
				if seat != data.winner and not witnessed_fall:
					continue
			elif not alive and not witnessed_fall:
				continue
			if pose.falling and not witnessed_fall:
				continue
			# Sample feet/head plus both shoulders with a real Godot perspective camera.
			for offset: Vector3 in [Vector3.ZERO, Vector3(0, 2.30, 0), Vector3(-0.85, 1.1, 0), Vector3(0.85, 1.1, 0)]:
				var p := pose.pos + offset
				var uv := camera.unproject_position(p) / Vector2(size)
				var bottom := 0.88 if frame.is_intro or (frame.is_outro and outro_age > 0.4) else 0.97
				if camera.is_position_behind(p) or uv.x < 0.035 or uv.x > 0.965 or uv.y < 0.145 or uv.y > bottom:
					_fail("%s F%d S%d P%d projected %s" % [aspect_str, i, frame.step, seat, uv])
					break
			checked_poses += 1
		checked_frames += 1
	# Check odd seek order after the forward run, including both ends and hitstop.
	for i in range(trace.size() - 1, -1, -7):
		if timeline.compute_camera(i, aspect) != trace[i]:
			_fail("%s changed when seeking to F%d" % [aspect_str, i])
	if peak_speed > 46.0 or peak_turn > 125.0:
		_fail("%s shot discontinuity: %.1f m/s, %.1f deg/s" % [aspect_str, peak_speed, peak_turn])
	if data.winner >= 0:
		var portrait := trace.back() as Dictionary
		var final := data.snapshots[last].units[data.winner].pos / 1000.0
		var mark := Vector3(final.x, 1.30, final.y)
		if (portrait.target as Vector3).distance_to(mark) > 0.30 or (portrait.eye as Vector3).distance_to(mark) > 7.5:
			_fail(aspect_str + " missed the winner's final portrait")
	print("%s: %.1f m/s, %.1f deg/s" % [aspect_str, peak_speed, peak_turn])


func _fail(message: String) -> void:
	failures += 1
	if failures <= 12:
		push_error(message)
