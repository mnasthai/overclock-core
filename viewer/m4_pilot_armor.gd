extends RefCounted
## Pilot armor attaches to the live torso. Waist pieces leave the spine clear for any booster.

var _rig: Node3D
var _torso: Node3D
var _front: Node3D
var _width: float
var _base: Material
var _accent: Material
var _dark: Material
var _trim: Material
var _metal: Material
var _glow: Material


func build(rig: Node3D, width: float, chest_y: float, nose: float) -> void:
	_rig = rig
	_torso = rig.torso_group
	_width = width
	_base = rig._mat_map["ArmorBase"]
	_accent = rig._mat_map["ArmorAccent"]
	_dark = rig._mat_map["DarkFrame"]
	_trim = rig._mat_map["PilotTrim"]
	_metal = rig._mat_map["HazardGold"]
	_glow = rig._mat_map["GlowCore"]
	_front = Node3D.new()
	_front.name = "PilotBreastplate"
	_front.position = Vector3(0, chest_y, nose - 0.039)
	_front.scale.x = width / 0.275
	_torso.add_child(_front)
	match rig.livery_id:
		"gemini_carbon":
			_build_gemini(false)
		"gemini_hydrogen":
			_build_gemini(true)
		"grok":
			_build_grok()
		"glm":
			_build_glm()
		"deepseek":
			_build_deepseek()
		"kimi":
			_build_kimi()
		"qwen":
			_build_qwen()
		"mimo":
			_build_mimo()
		"doubao":
			_build_doubao()


func _panel(label: String, outline: PackedVector2Array, paint: Material, mirror := 1.0,
		offset := Vector3.ZERO, relief := 0.018) -> MeshInstance3D:
	var contour := outline.duplicate()
	for i in range(contour.size()):
		contour[i].x *= mirror
	var part: MeshInstance3D = _rig._shell_plate(contour, relief, 0.013, paint)
	part.name = label
	part.position = offset
	part.rotation.x = -PI * 0.5
	_front.add_child(part, true)
	return part


func _hip(label: String, yaw: float, outline: PackedVector2Array, paint: Material,
		waist_y := 0.15, tilt := 60.0) -> MeshInstance3D:
	var angle := deg_to_rad(yaw)
	var part: MeshInstance3D = _rig._shell_plate(outline, 0.016, 0.014, paint)
	part.name = label
	part.position = Vector3(sin(angle) * _width * 0.78, waist_y, cos(angle) * _width * 0.63)
	part.rotation = Vector3(deg_to_rad(tilt), angle, 0)
	part.scale.x = _width / 0.275
	_torso.add_child(part, true)
	return part


func _inlay(parent: MeshInstance3D, outline: PackedVector2Array, paint: Material) -> void:
	var part: MeshInstance3D = _rig._shell_plate(outline, 0.002, 0.001, paint)
	part.position.y = 0.018
	part.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	parent.add_child(part)


func _diamond(radius: float, stretch := 1.0) -> PackedVector2Array:
	return [Vector2(-radius, 0), Vector2(0, radius * stretch),
		Vector2(radius, 0), Vector2(0, -radius * stretch)]


func _star() -> PackedVector2Array:
	return [Vector2(0, 0.050), Vector2(0.013, 0.016), Vector2(0.044, 0),
		Vector2(0.013, -0.014), Vector2(0, -0.054), Vector2(-0.013, -0.014),
		Vector2(-0.044, 0), Vector2(-0.013, 0.016)]


func _build_gemini(hydrogen: bool) -> void:
	var collar := PackedVector2Array([Vector2(0.022, -0.024), Vector2(0.102, 0.112), Vector2(0.240, 0.152),
		Vector2(0.271, 0.122), Vector2(0.132, 0.073), Vector2(0.053, -0.040)])
	var piping := PackedVector2Array([Vector2(0.045, -0.021), Vector2(0.119, 0.091), Vector2(0.257, 0.135),
		Vector2(0.247, 0.148), Vector2(0.107, 0.105), Vector2(0.028, -0.021)])
	for side: float in [-1.0, 1.0]:
		_panel("SailorCollar", collar, _base if hydrogen else _accent, side)
		_panel("SailorPiping", piping, _metal if hydrogen else _trim, side, Vector3(0, 0, -0.019), 0.006)
		if hydrogen:
			_panel("SuspenderPlate", [Vector2(0.088, 0.066), Vector2(0.123, 0.072),
				Vector2(0.126, -0.164), Vector2(0.076, -0.180)], _accent, side, Vector3(0, 0, -0.009))
			_panel("SuspenderBuckle", _diamond(0.025, 0.64), _metal, 1.0,
				Vector3(side * 0.099, -0.127, -0.035), 0.008)
		for fold in range(2):
			var tip := 0.20 + float(fold) * 0.025 if hydrogen else 0.295 - float(fold) * 0.032
			var petal := _hip("GeminiHipFin", side * (56.0 + float(fold) * 82.0),
				[Vector2(-0.071, -0.02), Vector2(0.061, -0.025), Vector2(0.095, tip * 0.78),
					Vector2(0.041, tip), Vector2(-0.074, tip * 0.88)], _base if hydrogen and fold == 0 else _accent)
			_inlay(petal, [Vector2(-0.064, tip * 0.74), Vector2(0.087, tip * 0.69),
				Vector2(0.078, tip * 0.80), Vector2(-0.058, tip * 0.87)], _trim)
	_panel("GeminiStarClasp", _star(), _metal, 1.0, Vector3(0, 0.044, -0.034), 0.017)
	_panel("GeminiClaspLight", _diamond(0.014), _glow, 1.0, Vector3(0, 0.044, -0.052), 0.004)
	_build_gemini_tail(hydrogen)


func _build_gemini_tail(hydrogen: bool) -> void:
	var tail := Node3D.new()
	tail.name = "GeminiTailFin"
	tail.position = Vector3(_width * 0.63, 0.091, _width * 0.54)
	tail.rotation.y = deg_to_rad(53.0 if hydrogen else 45.0)
	tail.scale = Vector3.ONE * (0.86 if hydrogen else 1.0)
	_torso.add_child(tail)
	# The curled rear blade is cantilevered from the hip, below the booster nozzles.
	var spar: MeshInstance3D = _rig._shell_plate([Vector2(-0.082, -0.056), Vector2(0.029, -0.048),
		Vector2(0.143, 0.068), Vector2(0.225, 0.142), Vector2(0.241, 0.221), Vector2(0.171, 0.197),
		Vector2(0.106, 0.147), Vector2(0.028, 0.078), Vector2(-0.081, 0.032)], 0.018, 0.020, _accent if hydrogen else _trim)
	tail.add_child(spar)
	_inlay(spar, [Vector2(0.054, 0.047), Vector2(0.169, 0.143), Vector2(0.213, 0.192),
		Vector2(0.178, 0.174), Vector2(0.032, 0.043)], _base if hydrogen else _accent)
	var tip: MeshInstance3D = _rig._shell_plate([Vector2(-0.040, -0.043), Vector2(0.032, -0.043),
		Vector2(0.092, 0.037), Vector2(0.084, 0.092), Vector2(0.026, 0.143), Vector2(-0.024, 0.127),
		Vector2(0.032, 0.071), Vector2(0.034, 0.051), Vector2(-0.025, 0.007)], 0.021, 0.016, _trim if hydrogen else _accent)
	tip.position = Vector3(0.208, 0.002, 0.187)
	tip.rotation.x = -0.46
	tail.add_child(tip)


func _build_grok() -> void:
	var lapel := PackedVector2Array([Vector2(0.046, 0.110), Vector2(0.169, 0.144), Vector2(0.239, 0.083),
		Vector2(0.148, 0.064), Vector2(0.175, 0.025), Vector2(0.054, -0.109)])
	_panel("RiderShirt", [Vector2(-0.108,0.137), Vector2(0.100,0.137), Vector2(0.056,-0.106),
		Vector2(0.022,-0.160), Vector2(-0.026,-0.159), Vector2(-0.061,-0.110)],
		_rig._mat_map["BrightSteel"], 1.0, Vector3(0, 0, 0.005), 0.014)
	for side: float in [-1.0, 1.0]:
		_panel("RiderLapel", lapel, _base, side)
		_panel("RiderLapelEdge", [Vector2(0.055, -0.075), Vector2(0.159, 0.025), Vector2(0.172, 0.022),
			Vector2(0.069, -0.074)], _metal, side, Vector3(0, 0, -0.018), 0.004)
	var tie := PackedVector2Array([Vector2(-0.035, 0.102), Vector2(0.035, 0.102), Vector2(0.019, 0.056),
		Vector2(0.034, -0.124), Vector2(0, -0.161), Vector2(-0.034, -0.127), Vector2(-0.016, 0.056)])
	_panel("RedTiePlate", tie, _trim, 1.0, Vector3(0, 0, -0.027))
	_panel("RiderTiePin", _diamond(0.017), _metal, 1.0, Vector3(0, 0.076, -0.045), 0.003)
	for yaw: float in [-120.0, -66.0, 67.0, 126.0]:
		var tartan := _hip("RiderTartan", yaw, [Vector2(-0.064, -0.02), Vector2(0.055, -0.025),
			Vector2(0.081, 0.208), Vector2(-0.071, 0.239)], _trim if yaw > 0 else _base)
		if yaw > 0:
			for band: float in [0.076, 0.141, 0.196]:
				_inlay(tartan, [Vector2(-0.058, band), Vector2(0.067, band - 0.008),
					Vector2(0.068, band + 0.003), Vector2(-0.059, band + 0.012)], _dark)
			_inlay(tartan, [Vector2(-0.034, 0.005), Vector2(-0.021, 0.006),
				Vector2(-0.024, 0.204), Vector2(-0.041, 0.211)], _base)


func _build_glm() -> void:
	var lapel := PackedVector2Array([Vector2(0.060, 0.126), Vector2(0.222, 0.146), Vector2(0.250, 0.040),
		Vector2(0.191, -0.122), Vector2(0.094, -0.157), Vector2(0.094, -0.016)])
	var coat := PackedVector2Array([Vector2(-0.083, -0.032), Vector2(0.078, -0.024),
		Vector2(0.089, 0.318), Vector2(0.060, 0.413), Vector2(-0.092, 0.396), Vector2(-0.114, 0.177)])
	for side: float in [-1.0, 1.0]:
		_panel("LabCoatLapel", lapel, _base, side)
		for yaw: float in [35.0, 114.0]:
			var shell := _hip("LabCoatPanel", side * yaw, coat, _base, 0.202, 73.0)
			_inlay(shell, [Vector2(-0.072, 0.334), Vector2(0.060, 0.346),
				Vector2(0.055, 0.366), Vector2(-0.067, 0.362)], _trim)
	_panel("LabCoatPocket", [Vector2(0.13, -0.019), Vector2(0.205, -0.009), Vector2(0.183, -0.078),
		Vector2(0.120, -0.081)], _trim, 1.0, Vector3(0, 0, -0.024), 0.007)
	_panel("TelemetryBadge", [Vector2(-0.052, 0.030), Vector2(0.047, 0.030), Vector2(0.048, -0.035),
		Vector2(-0.049, -0.035)], _dark, 1.0, Vector3(0, -0.096, -0.032), 0.010)
	_panel("TelemetrySignal", [Vector2(-0.038, 0.006), Vector2(0.038, 0.006), Vector2(0.038, -0.008),
		Vector2(-0.038, -0.008)], _glow, 1.0, Vector3(0, -0.091, -0.045), 0.004)


func _build_deepseek() -> void:
	var bib := PackedVector2Array([Vector2(0.025, 0.036), Vector2(0.100, 0.103), Vector2(0.219, 0.145),
		Vector2(0.263, 0.082), Vector2(0.185, -0.036), Vector2(0.062, -0.075)])
	for side: float in [-1.0, 1.0]:
		_panel("SonarBib", bib, _accent, side)
		_panel("SonarBibEdge", [Vector2(0.066,-0.073), Vector2(0.180,-0.041), Vector2(0.243,0.045),
			Vector2(0.240,0.080), Vector2(0.164,-0.025), Vector2(0.053,-0.057)],
			_metal, side, Vector3(0, 0, -0.018), 0.006)
		var foil := _hip("WhaleFluke", side * 47.0, [Vector2(-0.065, -0.024), Vector2(0.022, -0.027),
			Vector2(0.128, 0.055), Vector2(0.218, 0.203), Vector2(0.120, 0.164), Vector2(0.025, 0.124)],
			_accent, 0.152, 32.0)
		_inlay(foil, [Vector2(0.017, 0.019), Vector2(0.119, 0.068), Vector2(0.176, 0.154),
			Vector2(0.105, 0.104), Vector2(0.013, 0.052)], _trim)
	_panel("SonarCore", _star(), _metal, 1.0, Vector3(0, 0.034, -0.025))
	_panel("SonarCoreLight", _diamond(0.019), _glow, 1.0, Vector3(0, 0.034, -0.044), 0.003)


func _build_kimi() -> void:
	var mantle := PackedVector2Array([Vector2(0.029, 0.071), Vector2(0.113, 0.143), Vector2(0.229, 0.159),
		Vector2(0.251, 0.061), Vector2(0.197, -0.040), Vector2(0.126, 0.006), Vector2(0.043, 0.035)])
	var skirt := PackedVector2Array([Vector2(-0.058, -0.018), Vector2(0.052, -0.016),
		Vector2(0.088, 0.267), Vector2(0.077, 0.341), Vector2(-0.082, 0.351), Vector2(-0.095, 0.255)])
	for side: float in [-1.0, 1.0]:
		_panel("LunarMantle", mantle, _base, side)
		_panel("MantleFiligree", [Vector2(0.057,0.042), Vector2(0.135,0.023), Vector2(0.196,-0.022),
			Vector2(0.205,-0.009), Vector2(0.135,0.038), Vector2(0.063,0.060)],
			_metal, side, Vector3(0, 0, -0.019), 0.006)
		for yaw: float in [37.0, 90.0, 142.0]:
			var panel := _hip("CelestialSkirt", side * yaw, skirt, _accent, 0.165, 65.0)
			_inlay(panel, [Vector2(-0.070, 0.280), Vector2(0.069, 0.268), Vector2(0.070, 0.288),
				Vector2(-0.071, 0.302)], _trim)
			_inlay(panel, [Vector2(-0.017, 0.242), Vector2(0, 0.216),
				Vector2(0.017, 0.237), Vector2(0, 0.258)], _metal)
	_panel("MoonstoneMount", _diamond(0.048, 0.85), _metal, 1.0, Vector3(0.016, 0.048, -0.031))
	_panel("Moonstone", _diamond(0.025), _glow, 1.0, Vector3(0.016, 0.048, -0.051), 0.008)


func _build_qwen() -> void:
	for side: float in [-1.0, 1.0]:
		_panel("CloudCollar", [Vector2(0.036,0.069), Vector2(0.110,0.129), Vector2(0.230,0.142),
			Vector2(0.252,0.103), Vector2(0.173,0.042), Vector2(0.056,0.037)], _accent, side)
		_panel("CloudPiping", [Vector2(0.051,0.057), Vector2(0.140,0.061), Vector2(0.185,0.091),
			Vector2(0.218,0.134), Vector2(0.236,0.124), Vector2(0.191,0.074),
			Vector2(0.143,0.044), Vector2(0.059,0.041)],
			_base, side, Vector3(0, 0, -0.019), 0.006)
		for fold in range(3):
			var yaw := side * (45.0 + float(fold) * 47.0)
			var petal := _hip("OrchidPleat", yaw, [Vector2(-0.050,-0.010), Vector2(0.047,-0.016),
				Vector2(0.088,0.271), Vector2(0.065,0.372), Vector2(-0.077,0.345)],
				_accent if fold % 2 == 0 else _trim, 0.162, 65.0)
			_inlay(petal, [Vector2(-0.035,0.04), Vector2(-0.024,0.038),
				Vector2(0.005,0.322), Vector2(-0.007,0.333)], _metal)
		for row: float in [0.006, -0.054, -0.114]:
			_panel("CloudKnot", _diamond(0.031, 0.42), _metal, side,
				Vector3(side * 0.026, row, -0.035), 0.010)
	var fan := _hip("FoldingFanHeatSink", 93.0, [Vector2(-0.02,0.01), Vector2(-0.143,0.103),
		Vector2(-0.092,0.203), Vector2(0,0.228), Vector2(0.101,0.196), Vector2(0.149,0.100),
		Vector2(0.02,0.01)], _trim, 0.120, 42.0)
	for shift: float in [-0.069, 0, 0.069]:
		_inlay(fan, [Vector2(-0.008,0.03), Vector2(0.007,0.03),
			Vector2(shift + 0.008,0.142), Vector2(shift - 0.008,0.148)], _metal)


func _build_mimo() -> void:
	var white := PackedVector2Array([Vector2(0.052,0.077), Vector2(0.161,0.140), Vector2(0.254,0.106),
		Vector2(0.198,-0.109), Vector2(0.132,-0.141), Vector2(0.063,-0.067)])
	var hot := PackedVector2Array([Vector2(0.152,0.121), Vector2(0.226,0.111), Vector2(0.185,-0.110),
		Vector2(0.151,-0.129), Vector2(0.170,-0.054)])
	for side: float in [-1.0, 1.0]:
		_panel("JacketShell", white, _base, side)
		_panel("JacketSafetyStripe", hot, _accent, side, Vector3(0, 0, -0.019), 0.007)
		var vent := _hip("MiMoExhaustFairing", side * 42.0, [Vector2(-0.038,-0.008), Vector2(0.056,-0.017),
			Vector2(0.133,0.186), Vector2(0.128,0.258), Vector2(0.013,0.211)], _base, 0.212, 48.0)
		_inlay(vent, [Vector2(-0.012,0.023), Vector2(0.032,0.022), Vector2(0.115,0.211), Vector2(0.054,0.173)], _accent)
	_panel("JacketZipRail", [Vector2(0.030,0.118), Vector2(0.008,0.119), Vector2(-0.019,-0.128),
		Vector2(0.007,-0.131)], _accent, 1.0, Vector3(0, 0, -0.032), 0.013)
	_panel("JacketZipPull", _diamond(0.024, 0.8), _metal, 1.0, Vector3(0.017, 0.071, -0.050), 0.008)


func _build_doubao() -> void:
	var lapel := PackedVector2Array([Vector2(0.035,0.141), Vector2(0.171,0.154), Vector2(0.240,0.057),
		Vector2(0.151,0.062), Vector2(0.184,0.020), Vector2(0.077,-0.120), Vector2(0.061,-0.047)])
	for side: float in [-1.0, 1.0]:
		_panel("GraphiteLapel", lapel, _base, side)
		var hem := _hip("GraphiteHem", side * 128.0, [Vector2(-0.052,-0.019), Vector2(0.077,-0.016),
			Vector2(0.093,0.230), Vector2(-0.033,0.260), Vector2(-0.065,0.150)], _base, 0.155)
		_inlay(hem, [Vector2(-0.035,0.195), Vector2(0.083,0.169),
			Vector2(0.093,0.218), Vector2(-0.034,0.248)], _accent)
	_panel("GraphiteDiagonalSeam", [Vector2(-0.041,-0.117), Vector2(0.058,-0.033), Vector2(0.081,-0.035),
		Vector2(-0.035,-0.147)], _trim, 1.0, Vector3(0, 0, -0.017), 0.005)
	_panel("BeanInsignia", [Vector2(-0.044,0), Vector2(-0.036,0.026), Vector2(-0.012,0.036),
		Vector2(0.011,0.033), Vector2(0.041,0.015), Vector2(0.047,-0.003), Vector2(0.033,-0.027),
		Vector2(0.006,-0.029), Vector2(-0.018,-0.016)], _accent, 1.0,
		Vector3(0.113, 0.066, -0.040), 0.013)
	_panel("BeanInsigniaEdge", _diamond(0.018, 0.49), _metal, 1.0, Vector3(0.132, 0.078, -0.055), 0.005)
