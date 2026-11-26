extends SceneTree

const Replay := preload("res://m1_replay.gd")
const View := preload("res://m1_view.gd")
const EXPECTED_SECONDS := 0.4

class FallProbe extends View:
	var silhouettes: Array[Dictionary] = []

	func _body(pos: Vector2, angle: float, color: Color, alpha: float, _outline: bool, model_scale := 1.0) -> void:
		silhouettes.append({"pos": pos, "angle": angle, "color": color, "alpha": alpha, "size": model_scale})

var failures := 0


func _initialize() -> void:
	for fps in [20, 24, 30, 60, 120]:
		_check_fall(fps)
	if failures == 0:
		print("M1 fall animation checks passed (20, 24, 30, 60, 120 fps).")
	quit(0 if failures == 0 else 1)


func _check_fall(fps: int) -> void:
	var data := Replay.new()
	var start := Replay.Snapshot.new(0, -1)
	start.units.append(_unit(0, true, Vector2(1380, 1000), Vector2.ZERO))
	start.units.append(_unit(1, true, Vector2(3000, 4380), Vector2.ZERO))
	data.snapshots.append(start)

	var before := Replay.Snapshot.new(1, -1)
	before.units.append(_unit(0, true, Vector2(1000, 1000), Vector2(-380, 0)))
	before.units.append(_unit(1, true, Vector2(3000, 4000), Vector2(0, -380)))
	data.snapshots.append(before)

	var end := Replay.Snapshot.new(2, 0)
	var moving := _fall(end.step, 0, Vector2(1320, 1160))
	var stationary := _fall(end.step, 1, Vector2(3000, 4000))
	end.units.append(_unit(0, false, moving.pos, Vector2.ZERO, Vector2(0, 1024)))
	# Older replays can retain a velocity in the out snapshot.
	end.units.append(_unit(1, false, stationary.pos, Vector2(380, 0), Vector2(-1024, 0)))
	end.events.append(moving)
	end.events.append(stationary)
	data.snapshots.append(end)

	var view := FallProbe.new()
	view.setup(data, fps, -1)
	var first := view.first_frames[moving.step]
	var expected_frames := ceili(fps * EXPECTED_SECONDS)
	view.frame = first
	_check(is_zero_approx(view._fall_progress(moving)), "%d fps starts on the event frame" % fps)
	_check(view._fall_position(moving, 0.0).is_equal_approx(moving.pos), "moving fall starts at the event")
	_check(view._fall_position(moving, 0.5).is_equal_approx(Vector2(1480, 1240)),
		"the final displacement determines direction even when the previous velocity points left")
	_check(view._fall_position(stationary, 0.5).is_equal_approx(stationary.pos),
		"static collapse stays at its own event position even with nonzero velocity fields")
	_check_silhouettes(view, end, 0.0)
	var offset := floori(expected_frames * 0.5)
	view.frame = first + offset
	_check_silhouettes(view, end, float(offset) / (fps * EXPECTED_SECONDS))
	view.frame = first + expected_frames - 1
	_check(view._fall_progress(moving) < 1.0, "%d fps retains the final visible frame" % fps)
	view.frame += 1
	_check(view._fall_progress(moving) >= 1.0, "%d fps finishes after 0.4 seconds" % fps)
	view.silhouettes.clear()
	view._draw_world_effects(end.events)
	_check(view.silhouettes.is_empty(), "%d fps removes the faded silhouettes" % fps)
	view.free()


func _check_silhouettes(view: FallProbe, snapshot: Replay.Snapshot, progress: float) -> void:
	view.silhouettes.clear()
	view._draw_world_effects(snapshot.events)
	if view.silhouettes.size() != 2:
		_check(false, "both fall events draw a mech silhouette")
		return
	for seat in range(2):
		var unit := snapshot.units[seat]
		var body := view.silhouettes[seat]
		var displacement := Vector2(320, 160) if seat == 0 else Vector2.ZERO
		_check(body.pos.is_equal_approx(unit.pos + displacement * progress), "fall silhouette follows the event")
		_check(is_equal_approx(body.angle, unit.aim.angle() + 3.6 * progress), "fall silhouette rotates from its aim")
		_check(body.color.is_equal_approx(View.TEAM[seat]), "fall silhouette keeps its team color")
		_check(is_equal_approx(body.size, lerpf(1.0, 0.2, progress)), "fall silhouette shrinks to 20 percent")
		_check(is_equal_approx(body.alpha, 1.0 - progress), "fall silhouette fades out")


func _unit(seat: int, alive: bool, pos: Vector2, velocity: Vector2, aim := Vector2(1024, 0)) -> Replay.Unit:
	return Replay.Unit.new(("U %d %d %d %d %d %d %d %d 100 100 FREE 0 0 0 0 0 0 0 0 0 0 0 0 %d" % [
		seat, int(alive), pos.x, pos.y, velocity.x, velocity.y, aim.x, aim.y, 3 if alive else 0]).split(" "))


func _fall(step: int, target: int, pos: Vector2) -> Replay.Event:
	return Replay.Event.new(("E %d 10 -1 %d -1 %d %d 0 0 -1 0 NONE" % [step, target, pos.x, pos.y]).split(" "))


func _check(condition: bool, message: String) -> void:
	if not condition:
		failures += 1
		push_error(message)
