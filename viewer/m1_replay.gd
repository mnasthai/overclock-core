extends RefCounted
## The SPELL-ARENA 1 reader. The viewer takes all match state from these records.

const CFG_KEYS := ["W", "H", "CELL", "MAX_STEPS", "SHRINK_START", "SHRINK_EVERY", "FOG_REVEAL_STEPS"]
const MODES := ["FREE", "CAST_LOCK", "MELEE", "QB", "GUARD", "STAGGER", "CANCEL_RECOVERY"]
const END_REASONS := ["HP_KO", "ABYSS", "DOUBLE_KO", "TIME", "FORFEIT"]
const STANDARD_HARDWARE := ["STD_FRAME", "STD_BOOSTER", "BALANCED_CHIP"]
const FIXED_ARMAMENT := ["PULSE_BLADE", "NONE", "NONE", "3", "PULSE_RIFLE", "PULSE_RIFLE", "PULSE_RIFLE"]
const FRAMES := ["STD_FRAME", "LIGHT_FRAME", "HEAVY_FRAME"]
const BOOSTERS := ["STD_BOOSTER", "QUICK_BOOSTER", "ASSAULT_BOOSTER"]
const CHIPS := ["BALANCED_CHIP", "CQC_CHIP", "NEURAL_CHIP"]
const MELEE := ["PULSE_BLADE", "PILE_BUNKER", "LASER_WHIP"]
const OS_IDS := ["NONE", "DIRECT_BOOST", "BLIND_OVERDRIVE", "ASSAULT_ARMOR", "BUCKLER_EX", "KV_COMPRESS",
	"VAMP_SIPHON", "OVERCHARGE_CORE", "EMERGENCY_COOL", "FIRE_CONTROL", "CIRCUIT_BREAKER",
	"RETURN_BEACON", "PARRY_REPLY", "RECON_BEACON"]
const SLOT_LABELS := {
	"EMPTY": "—", "PULSE_RIFLE": "RIFLE", "SHOTGUN_PELLET": "SHOT", "BAZOOKA": "BAZ",
	"RAIL_BEAM": "RAIL", "MISSILE": "MSL", "PROX_MINE": "MINE", "GRAV_WELL": "GRAV",
	"DRONE_POD": "POD", "PHASE_ANCHOR": "PHASE", "RICOCHET_MOD": "RICO", "HOMING": "HOME",
	"PIERCE": "PIERCE", "HIGH_IMPACT": "IMP+", "HIGH_VEL": "VEL+", "THRUSTER_KICK": "KICK",
	"JAMMER": "JAM", "EMP_SLOW": "EMP", "TRIG_IMPACT": "ON HIT", "TRIG_TIMER": "TIMER",
	"TRIG_TRAIL": "TRAIL", "DUAL_SALVO": "DUAL", "TRIPLE_SALVO": "TRIPLE",
	"PRISM_WALL": "WALL", "OVERCLOCK": "OVCLK"
}

class Loadout:
	var frame_id: String
	var booster_id: String
	var chip_id: String
	var melee_id: String
	var os_ids: PackedStringArray
	var slots: PackedStringArray

	func _init(hardware: PackedStringArray, armament: PackedStringArray) -> void:
		frame_id = hardware[0]
		booster_id = hardware[1]
		chip_id = hardware[2]
		melee_id = armament[0]
		os_ids = armament.slice(1, 3)
		slots = armament.slice(4)

class Unit:
	var seat: int
	var alive: bool
	var pos: Vector2
	var velocity: Vector2
	var aim: Vector2
	var ap: int
	var attn: int
	var mode: String
	var ph: int
	var pc: int
	var cast_cd: int
	var rech_cd: int
	var qb_cd: int
	var guard_cd: int
	var melee_cd: int
	var stagger_t: int
	var slow_t: int
	var guard_t: int
	var qb_iframe: bool
	var seen_t: int
	var vis_mask: int
	var target_seen := PackedInt32Array()
	var qb_stage := 0

	func _init(p: PackedStringArray) -> void:
		seat = int(p[1])
		alive = p[2] == "1"
		pos = Vector2(int(p[3]), int(p[4]))
		velocity = Vector2(int(p[5]), int(p[6]))
		aim = Vector2(int(p[7]), int(p[8]))
		ap = int(p[9])
		attn = int(p[10])
		mode = p[11]
		ph = int(p[12])
		pc = int(p[13])
		cast_cd = int(p[14])
		rech_cd = int(p[15])
		qb_cd = int(p[16])
		guard_cd = int(p[17])
		melee_cd = int(p[18])
		stagger_t = int(p[19])
		slow_t = int(p[20])
		guard_t = int(p[21])
		qb_iframe = p[22] == "1"
		seen_t = int(p[23])
		vis_mask = int(p[24])
		if p.size() == 42:
			for i in range(25, 29):
				target_seen.append(int(p[i]))
			qb_stage = int(p[30])

class Projectile:
	var id: int
	var owner: int
	var kind: String
	var flags: int
	var pos: Vector2
	var velocity: Vector2
	var radius: int
	var age: int
	var distance: int
	var bounces_left: int

	func _init(p: PackedStringArray) -> void:
		id = int(p[1])
		owner = int(p[2])
		kind = p[3]
		flags = int(p[4])
		pos = Vector2(int(p[5]), int(p[6]))
		velocity = Vector2(int(p[7]), int(p[8]))
		radius = int(p[9])
		age = int(p[10])
		distance = int(p[11])
		bounces_left = int(p[12])

class Event:
	var step: int
	var code: int
	var actor: int
	var target: int
	var entity_id: int
	var pos: Vector2
	var damage: int
	var impact: int
	var aux: int
	var flags: int
	var source: String

	func _init(p: PackedStringArray) -> void:
		step = int(p[1])
		code = int(p[2])
		actor = int(p[3])
		target = int(p[4])
		entity_id = int(p[5])
		pos = Vector2(int(p[6]), int(p[7]))
		damage = int(p[8])
		impact = int(p[9])
		aux = int(p[10])
		flags = int(p[11])
		source = p[12]

class Snapshot:
	var step: int
	var wave: int
	var units: Array[Unit] = []
	var projectiles: Dictionary[int, Projectile] = {}
	var events: Array[Event] = []

	func _init(display_step: int, wave_index: int) -> void:
		step = display_step
		wave = wave_index

var cfg: Dictionary[String, int] = {}
var engine_id: String
var seat_count := 2
var seed: int
var map_id: String
var cols: int
var rows: int
var terrain := PackedStringArray()
var waves := PackedStringArray()
var player_names := PackedStringArray()
var max_ap := PackedInt32Array()
var loadouts: Array[Loadout] = []
var snapshots: Array[Snapshot] = []
# One deployment record fixes the endpoints for the lifetime of a prism wall.
var prism_ends: Dictionary[int, Vector2] = {}
var winner: int
var reason: String
var error := ""

var _lines := PackedStringArray()
var _cursor := 0


func read(path: String) -> bool:
	var file := FileAccess.open(path, FileAccess.READ)
	if file == null:
		return _fail("Cannot open " + path)
	var bytes := file.get_buffer(file.get_length())
	file.close()
	var content := bytes.get_string_from_utf8()
	if content.to_utf8_buffer() != bytes or content.contains("\r") or not content.ends_with("\n"):
		return _fail("Expected UTF-8 without BOM and LF-terminated lines")
	_lines = content.split("\n")
	_lines.resize(_lines.size() - 1)
	if _read_header() and _read_snapshots():
		_lines.clear()
		return true
	return false


func _fail(message: String) -> bool:
	if error.is_empty():
		error = "SPELL-ARENA 1 line %d: %s" % [maxi(1, _cursor), message]
	return false


func _take_line() -> String:
	if _cursor == _lines.size():
		return ""
	var line := _lines[_cursor]
	_cursor += 1
	return line


func _record(tag: String, size: int, split_limit := 0) -> PackedStringArray:
	var fields := _take_line().split(" ", true, split_limit)
	if fields.size() != size or fields[0] != tag or fields.has(""):
		_fail("Expected %s with %d fields" % [tag, size])
		return PackedStringArray()
	return fields


func _numbers(p: PackedStringArray, first: int, last: int, skip := -1) -> bool:
	for i in range(first, last + 1):
		if i != skip and not p[i].is_valid_int():
			return _fail("Expected an integer in %s field %d" % [p[0], i])
	return true


func _read_grid(symbols: String) -> PackedStringArray:
	var grid := PackedStringArray()
	for y in range(rows):
		var line := _take_line()
		if line.length() != cols:
			_fail("Expected a grid row of width %d" % cols)
			return PackedStringArray()
		for x in range(cols):
			if not symbols.contains(line[x]):
				_fail("Unknown grid symbol at column %d" % (x + 1))
				return PackedStringArray()
		grid.append(line)
	return grid


func _read_header() -> bool:
	if _take_line() != "SPELL-ARENA 1":
		return _fail("Unsupported replay header")
	var engine := _record("ENGINE", 2)
	if engine.is_empty() or engine[1] not in ["overclock-m1", "overclock-m2"]:
		return _fail("Unsupported replay engine")
	engine_id = engine[1]
	var p := _record("SEED", 2)
	if p.is_empty() or not _numbers(p, 1, 1):
		return false
	seed = int(p[1])
	if seed < 0 or seed > 4294967295:
		return _fail("Seed outside uint32")
	var mode := _take_line()
	if mode == "MODE 1 4" and engine_id == "overclock-m2":
		seat_count = 4
	elif mode != "MODE 0 2":
		return _fail("Unexpected MODE for " + engine_id)
	p = _record("CFG", CFG_KEYS.size() + 1)
	if p.is_empty():
		return false
	for i in range(CFG_KEYS.size()):
		var pair := p[i + 1].split("=")
		if pair.size() != 2 or pair[0] != CFG_KEYS[i] or not pair[1].is_valid_int():
			return _fail("Expected CFG field " + CFG_KEYS[i])
		cfg[pair[0]] = int(pair[1])
	if cfg.W <= 0 or cfg.H <= 0 or cfg.CELL <= 0 or cfg.MAX_STEPS <= 0 or cfg.SHRINK_START < 0 or cfg.SHRINK_EVERY <= 0 or cfg.FOG_REVEAL_STEPS < 0:
		return _fail("Invalid CFG dimensions or timing")
	p = _record("MAP", 4)
	if p.is_empty() or not _numbers(p, 2, 3):
		return false
	map_id = p[1]
	cols = int(p[2])
	rows = int(p[3])
	if cols <= 0 or rows <= 0 or cfg.W != cols * cfg.CELL or cfg.H != rows * cfg.CELL:
		return _fail("Map dimensions disagree with CFG")
	terrain = _read_grid(".#~\"*")
	if terrain.is_empty() or _take_line() != "WAVE":
		return _fail("Expected WAVE after the terrain grid")
	waves = _read_grid(".012345")
	if waves.is_empty():
		return false
	for seat in range(seat_count):
		p = _record("PLAYER", 4, 3)
		if p.is_empty() or not _numbers(p, 1, 2):
			return false
		var armor := int(p[2])
		if int(p[1]) != seat or armor <= 0 or armor > 2147483647 or p[3].strip_edges() != p[3]:
			return _fail("Invalid PLAYER record")
		max_ap.append(armor)
		player_names.append(p[3])
	if not _read_loadouts():
		return false
	return _take_line() == "FRAMES" or _fail("Expected FRAMES")


func _read_loadouts() -> bool:
	if engine_id == "overclock-m2":
		return _read_m2_loadouts()
	var width := 0
	var standard := PackedStringArray(STANDARD_HARDWARE)
	var fixed := PackedStringArray(FIXED_ARMAMENT)
	for seat in range(2):
		var p := _take_line().split(" ")
		if p.size() not in [9, 12] or p[0] != "LOADOUT" or p[1] != str(seat) or p.has(""):
			return _fail("Malformed M1 LOADOUT")
		if width != 0 and p.size() != width:
			return _fail("Mixed M1 LOADOUT formats")
		width = p.size()
		var hardware := p.slice(2, 5) if width == 12 else standard
		var armament := p.slice(5 if width == 12 else 2)
		if hardware != standard or armament != fixed:
			return _fail("Unexpected M1 LOADOUT")
		loadouts.append(Loadout.new(hardware, armament))
	return true


func _read_m2_loadouts() -> bool:
	for seat in range(seat_count):
		var p := _take_line().split(" ")
		if p.size() < 12 or p.size() > 15 or p.has("") or p[0] != "LOADOUT" or p[1] != str(seat):
			return _fail("Malformed M2 LOADOUT")
		if p[2] not in FRAMES or p[3] not in BOOSTERS or p[4] not in CHIPS or p[5] not in MELEE:
			return _fail("Unknown M2 LOADOUT hardware or melee")
		if p[6] not in OS_IDS or p[7] not in OS_IDS or (p[6] != "NONE" and p[6] == p[7]):
			return _fail("Invalid M2 LOADOUT firmware")
		if p[8] != str(p.size() - 9):
			return _fail("M2 LOADOUT cap disagrees with slot count")
		var kit := Loadout.new(p.slice(2, 5), p.slice(5))
		for slot in kit.slots:
			if not SLOT_LABELS.has(slot):
				return _fail("Unknown M2 LOADOUT slot " + slot)
		if kit.os_ids.has("KV_COMPRESS") and kit.slots.size() == 6 and kit.slots[5] != "EMPTY":
			return _fail("M2 LOADOUT violates KV_COMPRESS capacity")
		loadouts.append(kit)
	return true


func _read_snapshots() -> bool:
	while _cursor < _lines.size() and _lines[_cursor].begins_with("S "):
		if not _read_snapshot():
			return false
	if snapshots.is_empty():
		return _fail("Expected an initial S 0 snapshot")
	var p := _record("END", 4)
	if p.is_empty() or not _numbers(p, 1, 2):
		return false
	winner = int(p[2])
	reason = p[3]
	if int(p[1]) != snapshots.size() - 1 or winner < -1 or winner >= seat_count or not END_REASONS.has(reason):
		return _fail("Invalid END result")
	return _cursor == _lines.size() or _fail("Found records after END")


func _read_snapshot() -> bool:
	var p := _record("S", 5)
	if p.is_empty() or not _numbers(p, 1, 4):
		return false
	var step := int(p[1])
	var wave := int(p[2])
	var entity_count := int(p[3])
	var event_count := int(p[4])
	if step != snapshots.size() or step > cfg.MAX_STEPS or wave < -1 or wave > 5 or entity_count < 0 or event_count < 0:
		return _fail("Invalid step, wave or record count")
	if step == 0 and (wave != -1 or event_count != 0):
		return _fail("Invalid initial snapshot")
	var snapshot := Snapshot.new(step, wave)
	for seat in range(seat_count):
		p = _take_line().split(" ")
		if (p.size() != 25 and (p.size() != 42 or engine_id != "overclock-m2")) or p[0] != "U" or p.has(""):
			return _fail("Invalid U record width")
		if not _numbers(p, 1, p.size() - 1, 11):
			return false
		if int(p[1]) != seat or not ["0", "1"].has(p[2]) or not MODES.has(p[11]) or not ["0", "1"].has(p[22]):
			return _fail("Invalid U identity or mode")
		var unit := Unit.new(p)
		if step == 0 and engine_id == "overclock-m2" and unit.ap != max_ap[seat]:
			return _fail("Initial U armor disagrees with PLAYER")
		var last_seen := 0 if step == 0 else snapshots[step - 1].units[seat].seen_t
		if unit.seen_t < last_seen or unit.seen_t > step or unit.vis_mask < 0 or unit.vis_mask >= (1 << seat_count):
			return _fail("Invalid U observation history")
		if unit.ap < 0 or unit.ap > max_ap[seat] or unit.attn < 0 or unit.attn > 100 or unit.pc < 0 or unit.pc >= loadouts[seat].slots.size():
			return _fail("Invalid U armor, attitude or fire control state")
		for target in range(mini(seat_count, unit.target_seen.size())):
			var ts := unit.target_seen[target]
			if ts < 0 or ts > step:
				return _fail("Invalid enemy observation timestamp")
		snapshot.units.append(unit)
	var last_id := -1
	for _i in range(entity_count):
		p = _record("P", 13)
		if p.is_empty() or not _numbers(p, 1, 12, 3):
			return false
		var projectile := Projectile.new(p)
		if projectile.id <= last_id or projectile.owner < 0 or projectile.owner >= seat_count:
			return _fail("Invalid or unordered P record")
		if projectile.radius <= 0 or projectile.age < 0 or projectile.distance < 0:
			return _fail("Invalid P radius, age or travel distance")
		snapshot.projectiles[projectile.id] = projectile
		last_id = projectile.id
	for _i in range(event_count):
		p = _record("E", 13)
		if p.is_empty() or not _numbers(p, 1, 11):
			return false
		var event := Event.new(p)
		var max_code := 14 if engine_id == "overclock-m2" else 12
		if event.step != step or event.code < 1 or event.code > max_code:
			return _fail("E record has an invalid display step or code")
		if event.actor < -1 or event.actor >= seat_count or event.target < -1 or event.target >= seat_count:
			return _fail("E record uses an invalid seat")
		if (event.code in [1, 2] and event.actor < 0) or (event.code in [10, 11] and event.target < 0):
			return _fail("E record is missing a required seat")
		if event.code == 13:
			if event.entity_id < 0 or event.actor < 0 or event.source not in ["PRISM_WALL", "RAIL_BEAM", "PHASE_ANCHOR"]:
				return _fail("Invalid M2 geometry event")
			if event.source == "PRISM_WALL":
				prism_ends[event.entity_id] = event.pos
		snapshot.events.append(event)
	snapshots.append(snapshot)
	return true
