extends RefCounted
## Player names in SPELL-ARENA 1 select authored cosmetics independently of the loadout.

const ROSTER: JSON = preload("res://assets/portraits/pilots.json")


static func for_player(player_name: String) -> String:
	var key := player_name.strip_edges().to_lower()
	for pilot: String in ROSTER.data:
		var entry: Dictionary = ROSTER.data[pilot]
		var source: String = entry["source"]
		if key == pilot or key == source.get_basename().to_lower():
			return pilot
		for alias: String in entry.get("aliases", []):
			if key == alias.to_lower():
				return pilot
	return ""


static func visor_center(pilot: String) -> Vector2:
	var uv: Array = ROSTER.data[pilot]["visor_uv"]
	return Vector2(uv[0], uv[1])


static func paint_for(pilot: String) -> Dictionary:
	var entry: Dictionary = ROSTER.data.get(pilot, {})
	return entry.get("paint", {})


static func display_name(pilot: String) -> String:
	var entry: Dictionary = ROSTER.data[pilot]
	return entry.get("label", pilot.capitalize())
