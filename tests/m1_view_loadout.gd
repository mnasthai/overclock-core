extends SceneTree

const Replay := preload("res://m1_replay.gd")
const View := preload("res://m1_view.gd")
const IDENTIFIERS := "STD_FRAME STD_BOOSTER BALANCED_CHIP "
const ARMAMENT := "PULSE_BLADE NONE NONE 3 PULSE_RIFLE PULSE_RIFLE PULSE_RIFLE"

var failures := 0


func _initialize() -> void:
	var path := ProjectSettings.globalize_path("res://").path_join("../docs/TERMINOLOGY_AND_VFX.md")
	var doc := FileAccess.get_file_as_string(path).replace("\r\n", "\n")
	var start := doc.find("SPELL-ARENA 1\nENGINE overclock-m1\nSEED 7\n")
	var end := doc.find("\n```", start) if start >= 0 else -1
	if start < 0 or end < 0:
		push_error("M1 LOADOUT checks could not find the documented replay sample.")
		quit(1)
		return
	var sample := doc.substr(start, end - start + 1)
	var file_path := OS.get_temp_dir().path_join("m1-view-loadout-%d-%d.txt" % [OS.get_process_id(), Time.get_ticks_usec()])
	_check_case(file_path, sample, "documented current header", true)
	var legacy := sample.replace(IDENTIFIERS, "")
	_check_case(file_path, legacy, "both old headers", true)
	_check_case(file_path, sample.replace("LOADOUT 1 " + IDENTIFIERS, "LOADOUT 1 "), "mixed widths", false)
	_check_case(file_path, sample.replace("BALANCED_CHIP ", ""), "missing chip", false)
	_check_case(file_path, sample.replace("STD_BOOSTER ", ""), "missing booster", false)
	_check_case(file_path, sample.replace("STD_FRAME ", "LIGHT_FRAME "), "nonstandard hardware", false)
	_check_case(file_path, sample.replace("NONE NONE 3", "DIRECT_BOOST NONE 3"), "nonempty firmware", false)
	_check_case(file_path, sample.replace("NONE NONE 3", "NONE NONE 4"), "wrong slot capacity", false)
	_check_case(file_path, legacy.replace("PULSE_BLADE", "LASER_WHIP"), "wrong legacy melee", false)
	_check_case(file_path, legacy.replace("PULSE_RIFLE PULSE_RIFLE PULSE_RIFLE", "PULSE_RIFLE PULSE_RIFLE EMPTY"),
		"wrong legacy slot", false)
	DirAccess.remove_absolute(file_path)
	_check_caption_sources()
	if failures == 0:
		print("M1 LOADOUT checks passed.")
	quit(0 if failures == 0 else 1)


func _check_case(path: String, contents: String, label: String, expected: bool) -> void:
	var file := FileAccess.open(path, FileAccess.WRITE)
	if file == null:
		_check(false, label + ": could not write replay")
		return
	file.store_string(contents)
	file.close()
	var replay := Replay.new()
	if not _check(replay.read(path) == expected, label + ": " + replay.error):
		return
	if not expected:
		_check(replay.error.contains("LOADOUT"), label + ": rejection names the record")
		return
	if not _check(replay.loadouts.size() == 2, label + ": both seats parsed"):
		return
	var view := View.new()
	var font := ThemeDB.fallback_font
	for loadout in replay.loadouts:
		var ids := [loadout.frame_id, loadout.booster_id, loadout.chip_id]
		_check(" ".join(ids) + " " == IDENTIFIERS, label + ": three standard hardware IDs")
		_check(loadout.melee_id == "PULSE_BLADE" and loadout.os_ids == PackedStringArray(["NONE", "NONE"]),
			label + ": melee and both firmware sockets")
		_check(loadout.slots == PackedStringArray(ARMAMENT.split(" ").slice(4)),
			label + ": three pulse rifle slots")
		var hardware := view._hardware_caption(loadout)
		var firmware := view._firmware_caption(loadout)
		_check(hardware == "STD FRAME / STD BOOSTER / BALANCED CHIP" and firmware == "OS NONE",
			label + ": HUD renders the fixed loadout")
		_check(font.get_string_size(hardware, HORIZONTAL_ALIGNMENT_LEFT, -1, 12).x <= 286,
			label + ": hardware caption fits its HUD column")
		_check(font.get_string_size(firmware, HORIZONTAL_ALIGNMENT_LEFT, -1, 11).x <= 56,
			label + ": firmware caption fits its HUD column")
	view.free()


func _check_caption_sources() -> void:
	var view := View.new()
	var hardware := PackedStringArray(["TEST_FRAME", "TEST_BOOSTER", "TEST_CHIP"])
	var armament := ARMAMENT.split(" ")
	armament[2] = "TEST_OS"
	var loadout := Replay.Loadout.new(hardware, armament)
	_check(view._hardware_caption(loadout) == "TEST FRAME / TEST BOOSTER / TEST CHIP",
		"hardware caption reads all three loadout fields")
	_check(view._firmware_caption(loadout) == "OS TEST OS", "firmware caption reads the supplied sockets")
	view.free()


func _check(condition: bool, message: String) -> bool:
	if not condition:
		failures += 1
		push_error(message)
	return condition
