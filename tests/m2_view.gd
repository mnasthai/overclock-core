extends SceneTree

const Replay := preload("res://m1_replay.gd")
const View := preload("res://m1_view.gd")
const KITS := [
	"STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 3 PULSE_RIFLE EMPTY EMPTY",
	"HEAVY_FRAME STD_BOOSTER NEURAL_CHIP LASER_WHIP OVERCHARGE_CORE NONE 3 THRUSTER_KICK RAIL_BEAM PRISM_WALL",
	"LIGHT_FRAME ASSAULT_BOOSTER CQC_CHIP PILE_BUNKER ASSAULT_ARMOR VAMP_SIPHON 4 PHASE_ANCHOR HIGH_IMPACT SHOTGUN_PELLET SHOTGUN_PELLET",
	"HEAVY_FRAME QUICK_BOOSTER NEURAL_CHIP LASER_WHIP KV_COMPRESS BUCKLER_EX 6 RICOCHET_MOD DUAL_SALVO PULSE_RIFLE MISSILE DRONE_POD EMPTY",
]
const MAX_AP := [100, 125, 70, 125]
const POS := [Vector2i(1600, 1200), Vector2i(7600, 1000), Vector2i(1600, 5400), Vector2i(8200, 5000)]
var failures := 0


func _initialize() -> void:
	var path := OS.get_temp_dir().path_join("m2-view-%d-%d.txt" % [OS.get_process_id(), Time.get_ticks_usec()])
	_test_mode(path, 2)
	_test_mode(path, 4)
	# Playback uses the referee's effective armor, including firmware.
	var revised_armor := [160, 200, 118, 200]
	var revised := _read(path, _sample(4, revised_armor))
	if _check(revised.error.is_empty(), "reads recorded armor after a balance change"):
		_check(revised.max_ap == PackedInt32Array(revised_armor), "HUD armor maxima match PLAYER records")
		_check(revised.snapshots[1].units[2].ap == 50, "subsequent frames preserve actual remaining armor")
	var sample := _sample(4)
	_reject(path, sample.replace("MODE 1 4", "MODE 0 4"), "mode/seat count")
	_reject(path, sample.replace("overclock-m2", "overclock-m1"), "M1 cannot consume four seats")
	_reject(path, sample.replace("PLAYER 2 70", "PLAYER 2 80"), "PLAYER max AP mismatching initial U")
	_reject(path, sample.replace("PLAYER 2 70", "PLAYER 2 0"), "zero max AP")
	_reject(path, sample.replace("0 50 100 FREE", "0 126 100 FREE"), "later armor exceeding max AP")
	_reject(path, sample.replace("KV_COMPRESS BUCKLER_EX", "KV_COMPRESS KV_COMPRESS"), "duplicate OS")
	_reject(path, sample.replace("MISSILE DRONE_POD EMPTY", "MISSILE DRONE_POD MISSILE"), "occupied KV slot 6")
	_reject(path, sample.replace("DRONE_POD EMPTY", "NOT_A_MODULE EMPTY"), "unknown module")
	_reject(path, sample.replace("END 1 3 TIME", "END 1 4 TIME"), "winner outside match")
	_reject(path, sample.replace("0 PRISM_WALL\nEND", "0 UNKNOWN\nEND"), "unrecognized geometry")
	DirAccess.remove_absolute(path)
	for actual in OS.get_cmdline_user_args():
		var data := Replay.new()
		if _check(data.read(actual), "reading " + actual + ": " + data.error):
			_check(data.engine_id == "overclock-m2", "actual M2 ruleset")
			_check(data.snapshots.size() > 1 and data.loadouts.size() == data.seat_count, "actual frame count and seats")
			print("Godot M2 replay: %d seats, %d snapshots, END %d %d %s" % [data.seat_count, data.snapshots.size(),
				data.snapshots.size() - 1, data.winner, data.reason])
	if failures == 0:
		print("M2 replay and view checks passed.")
	quit(0 if failures == 0 else 1)


func _sample(count: int, armor: Array = MAX_AP) -> String:
	var lines := PackedStringArray(["SPELL-ARENA 1", "ENGINE overclock-m2", "SEED 7", "MODE 1 4" if count == 4 else "MODE 0 2",
		"CFG W=10000 H=6500 CELL=500 MAX_STEPS=1 SHRINK_START=480 SHRINK_EVERY=80 FOG_REVEAL_STEPS=6", "MAP view_test 20 13"])
	for i in range(13):
		lines.append("....................")
	lines.append("WAVE")
	for i in range(13):
		lines.append("....................")
	for seat in range(count):
		lines.append("PLAYER %d %d Pilot %d" % [seat, armor[seat], seat])
	for seat in range(count):
		lines.append("LOADOUT %d %s" % [seat, KITS[seat]])
	lines.append("FRAMES")
	for step in range(2):
		lines.append("S %d -1 %d %d" % [step, step, 5 * step])
		for seat in range(count):
			var pos: Vector2i = POS[seat]
			var ap: int = armor[seat] if step == 0 or seat == count - 1 else 50
			var pc := 4 if step > 0 and seat == 3 else 0
			lines.append("U %d 1 %d %d 0 0 1024 0 %d 100 FREE 0 %d 0 0 0 0 0 0 0 0 0 0 %d" % [
				seat, pos.x, pos.y, ap, pc, (1 << count) - 1])
		if step > 0:
			lines.append("P 7 1 PRISM_WALL 0 5000 3000 0 0 50 1 0 0")
			lines.append("E 1 1 1 -1 6 2200 3000 0 0 0 0 RAIL_BEAM")
			lines.append("E 1 1 1 -1 7 5000 3000 0 0 2 0 PRISM_WALL")
			lines.append("E 1 13 %d -1 4 1600 5400 0 0 -1 0 PHASE_ANCHOR" % (count - 1))
			lines.append("E 1 13 1 -1 6 5000 3000 0 0 -1 0 RAIL_BEAM")
			lines.append("E 1 13 1 -1 7 5000 1750 0 0 -1 0 PRISM_WALL")
	lines.append("END 1 %d TIME" % (count - 1))
	return "\n".join(lines) + "\n"


func _read(path: String, content: String) -> Replay:
	var file := FileAccess.open(path, FileAccess.WRITE)
	file.store_string(content)
	file.close()
	var data := Replay.new()
	data.read(path)
	return data


func _test_mode(path: String, count: int) -> void:
	var data := _read(path, _sample(count))
	if not _check(data.error.is_empty(), "%d-seat input: %s" % [count, data.error]):
		return
	_check(data.seat_count == count and data.winner == count - 1, "correct 2/4-seat result")
	_check(data.prism_ends[7] == Vector2(5000, 1750), "oriented prism endpoint")
	var view := View.new()
	view.setup(data, 30, count - 1)
	view.frame = view.first_frames[1]
	_check(view.pov == count - 1 and view._phase_jump(data.snapshots[1], count - 1), "POV and actual phase event")
	var positions := PackedVector2Array()
	for unit in data.snapshots[1].units:
		positions.append(unit.pos)
	var camera := view._make_camera(positions, data.snapshots[1].events, data.snapshots[1])
	for pos in positions:
		_check(view.arena_rect.has_point(camera.screen(pos)), "camera includes every active seat")
	_check(view._hardware_caption(data.loadouts[1]).contains("HEAVY FRAME") and
		view._firmware_caption(data.loadouts[1]).contains("OVERCHARGE CORE"), "HUD from equipment")
	_check(Replay.SLOT_LABELS.size() == 25, "24 distinct slot labels plus empty")
	view.free()


func _reject(path: String, content: String, detail: String) -> void:
	_check(not _read(path, content).error.is_empty(), "rejects " + detail)


func _check(ok: bool, message: String) -> bool:
	if not ok:
		failures += 1
		push_error(message)
	return ok
