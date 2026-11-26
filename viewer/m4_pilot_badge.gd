extends RefCounted
## A portrait projected onto the floor at a named pilot's feet.

const FLOOR_PORTRAIT := preload("res://mech_pilot_badge.gdshader")

static func make(pilot: String, radius: float) -> MeshInstance3D:
	var texture: Texture2D = load("res://assets/portraits/%s-floor.png" % pilot)
	var ink := ShaderMaterial.new()
	ink.shader = FLOOR_PORTRAIT
	ink.set_shader_parameter("portrait", texture)
	ink.set_shader_parameter("diameter", radius * 2.28)
	ink.render_priority = -1
	var sheet := PlaneMesh.new()
	sheet.size = Vector2.ONE
	var badge := MeshInstance3D.new()
	badge.name = "PilotFloorPortrait"
	badge.mesh = sheet
	badge.material_override = ink
	badge.position.y = 0.029
	badge.extra_cull_margin = 2.6
	badge.cast_shadow = GeometryInstance3D.SHADOW_CASTING_SETTING_OFF
	return badge
