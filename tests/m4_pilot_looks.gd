extends SceneTree
## Godot --headless --path viewer --script ../tests/m4_pilot_looks.gd

const Replay := preload("res://m1_replay.gd")
const View := preload("res://m4_view3d.gd")
const Mech := preload("res://m4_mech_rig.gd")
const Pilots := preload("res://m4_pilot_liveries.gd")
const Timeline := preload("res://m4_timeline.gd")
const NEW_ARMOR := {
	"gemini_carbon": "GeminiTailFin", "gemini_hydrogen": "SuspenderPlate",
	"grok": "RedTiePlate", "glm": "LabCoatPanel", "deepseek": "WhaleFluke",
	"kimi": "CelestialSkirt", "qwen": "FoldingFanHeatSink", "mimo": "JacketZipRail",
	"doubao": "BeanInsignia",
}

var failures := 0


func _initialize() -> void:
	_run.call_deferred()


func _run() -> void:
	var data := Replay.new()
	if not data.read(ProjectSettings.globalize_path("res://../replays/astra-sol.txt")):
		printerr(data.error)
		quit(1)
		return
	var first := _view(data)
	_check_seat(first, 0, "astra", "astra")
	_check_seat(first, 1, "sol", "sol")
	_check(first.hud_ctrl.pilot_duel, "named duel intro")
	var astra := _accent(first.rigs[0])
	var sol := _accent(first.rigs[1])
	_check(astra != sol, "pilot accent paints differ on the same light frame")
	first.free()

	data.player_names[0] = "GPT_小_Sol"
	data.player_names[1] = "GPT_大_Astra"
	data.loadouts[1].frame_id = "HEAVY_FRAME"
	var swap := _view(data)
	_check_seat(swap, 0, "sol", "sol")
	_check_seat(swap, 1, "astra", "astra")
	_check(_accent(swap.rigs[0]) == sol and _accent(swap.rigs[1]) == astra, "paint follows the pilot across seats and frames")
	_check(is_instance_valid(swap.rigs[1].quad_chassis), "heavy chassis remains visible under Astra's head")
	swap.free()

	data.player_names[0] = "Solstice"
	data.player_names[1] = "Astra-Reserve"
	data.loadouts[0].frame_id = "STD_FRAME"
	var generic := _view(data)
	_check_seat(generic, 0, "std", "STD_FRAME")
	_check_seat(generic, 1, "heavy", "HEAVY_FRAME")
	_check(not generic.hud_ctrl.pilot_duel, "unregistered players use the standard introduction")
	generic.free()
	_check_new_pilots()
	_check_expanded_roster()
	if failures == 0:
		print("M4 pilot looks OK: 13 pilot looks, three frames, swapped seats, expressions, portraits and generic fallbacks.")
	quit(int(failures > 0))


func _check_new_pilots() -> void:
	var duel := Replay.new()
	if not duel.read(ProjectSettings.globalize_path("res://../replays/fable-opus.txt")):
		_check(false, duel.error)
		return
	var view := _view(duel)
	_check_seat(view, 0, "fable", "fable")
	_check_seat(view, 1, "opus", "opus")
	var fable := _accent(view.rigs[0])
	var opus := _accent(view.rigs[1])
	_check(fable != opus and view.hud_ctrl.pilot_duel, "Fable and Opus on standard frames")
	for rig in view.rigs:
		_check_expressions(rig)
	view.free()
	duel.player_names[0] = "Claude_大_Opus"
	duel.player_names[1] = "  claude FABLE  "
	duel.loadouts[0].frame_id = "HEAVY_FRAME"
	duel.loadouts[1].frame_id = "LIGHT_FRAME"
	var swapped := _view(duel)
	_check_seat(swapped, 0, "opus", "opus")
	_check_seat(swapped, 1, "fable", "fable")
	_check(is_instance_valid(swapped.rigs[0].quad_chassis), "Opus on a heavy frame")
	_check(_accent(swapped.rigs[0]) == opus and _accent(swapped.rigs[1]) == fable, "paints survive seat/frame changes")
	_check(Pilots.for_player("Claude Opus") == "opus" and Pilots.for_player("Fable-Reserve").is_empty(), "exact pilot aliases")
	swapped.free()


func _check_expanded_roster() -> void:
	var seen := {}
	for name: String in ["gemini-sisters", "grok-glm-deepseek-kimi", "qwen-mimo-doubao-hydrogen"]:
		var data := Replay.new()
		if not data.read(ProjectSettings.globalize_path("res://../replays/%s.txt" % name)):
			_check(false, data.error)
			continue
		var view := _view(data)
		for seat in range(data.seat_count):
			var id := Pilots.for_player(data.player_names[seat])
			if not NEW_ARMOR.has(id):
				_check(false, "missing expanded pilot " + data.player_names[seat])
				continue
			seen[id] = true
			_check_seat(view, seat, id, id)
			var rig := view.rigs[seat]
			_check_expressions(rig)
			var expected: String = Pilots.paint_for(id)["accent"]
			_check(_accent(rig) == Color(expected), "replay livery " + id)
			if id.begins_with("gemini_"):
				var rose: StandardMaterial3D = rig.eyes_normal.get_child(0).material_override
				var amber: StandardMaterial3D = rig.eyes_normal.get_child(1).material_override
				_check(rose.albedo_color.b > amber.albedo_color.b, "Gemini iris colors " + id)
		view.free()
	_check(seen.size() == NEW_ARMOR.size(), "all nine added pilots appear in actual replays")
	_check(Pilots.for_player("  Gemini 小  ") == "gemini_hydrogen" and Pilots.for_player("Gemini") == "gemini_carbon", "Gemini labels resolve independently")
	_check(Pilots.for_player("千问") == "qwen" and Pilots.for_player("豆包") == "doubao", "localized pilot labels")
	_check(Pilots.for_player("文心").is_empty() and Pilots.for_player("ERNIE").is_empty(), "unregistered Wenxin")
	for id: String in NEW_ARMOR:
		for frame_id: String in ["LIGHT_FRAME", "STD_FRAME", "HEAVY_FRAME"]:
			var loadout := Replay.Loadout.new([frame_id, "STD_BOOSTER", "BALANCED_CHIP"],
				["PULSE_BLADE", "NONE", "NONE", "3", "PULSE_RIFLE", "_", "_"])
			var rig := Mech.new()
			root.add_child(rig)
			rig.build(3, loadout, id)
			var matches := rig.torso_group.find_children(NEW_ARMOR[id] + "*", "Node3D", true, false)
			_check(not matches.is_empty(), "%s armor on %s" % [id, frame_id])
			_check(is_instance_valid(rig.quad_chassis) == (frame_id == "HEAVY_FRAME"), "%s chassis on %s" % [id, frame_id])
			rig.free()


func _check_expressions(rig: Mech) -> void:
	var pose := Timeline.UnitPose.new()
	var eyes := [rig.eyes_normal, rig.eyes_intense, rig.eyes_stagger, rig.eyes_happy]
	for expression in range(eyes.size()):
		pose.expression = expression
		rig.apply_pose(pose, 0)
		for i in range(eyes.size()):
			_check(eyes[i].visible == (i == expression), "%s expression %d" % [rig.livery_id, expression])


func _view(data: Replay) -> View:
	var view := View.new()
	view.setup(data, 30, -1, 45, 2)
	root.add_child(view)
	view.set_process(false)
	return view


func _check_seat(view: View, seat: int, head: String, portrait: String) -> void:
	var rig := view.rigs[seat]
	var loaded := false
	for part in rig.head_node.find_children("*", "Node3D", true, false):
		if part.scene_file_path == "res://assets/models/head_%s.glb" % head:
			loaded = true
			break
	_check(loaded, "loaded head " + head)
	if head == "fable":
		_check(rig.torso_group.has_node("MantleLeft") and rig.torso_group.has_node("MantleRight") and rig.torso_group.has_node("BeltLantern"), "Fable mantle and belt lantern")
	elif head == "opus":
		_check(rig.torso_group.find_children("SkirtPleat_*", "MeshInstance3D", false, false).size() == 6 and rig.torso_group.has_node("WaistChronometer"), "Opus skirt plates and watch")
	_check(view.hud_ctrl.portrait_keys[seat] == portrait and view.hud_ctrl.portraits[portrait] != null, "HUD portrait " + portrait)
	if Pilots.ROSTER.data.has(head):
		var ink := rig.team_ring.material_override as ShaderMaterial
		_check(ink != null and ink.shader.resource_path == "res://mech_pilot_badge.gdshader", "floor portrait shader")
		if ink != null:
			var face: Texture2D = ink.get_shader_parameter("portrait")
			_check(face != null and face.resource_path.ends_with("/%s-floor.png" % head), "illustrated floor portrait " + head)
	else:
		_check(rig.team_ring.material_override is StandardMaterial3D, "generic tactical ring")
	_check(rig.team_color == Mech.seat_color(seat), "seat identification %d" % seat)
	_check(rig.eyes_normal.is_inside_tree() and rig.eyes_stagger.is_inside_tree(), "visor expression rig")


func _accent(rig: Mech) -> Color:
	return rig._mat_map["ArmorAccent"].get_shader_parameter("lit_paint")


func _check(ok: bool, context: String) -> void:
	if not ok:
		failures += 1
		printerr("FAIL ", context)
