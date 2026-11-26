"""Contestant equipment, score-difference credits, preview and lock transactions."""
from __future__ import annotations

import copy
import json
from collections import Counter
from dataclasses import dataclass, field
from typing import Any
from fractions import Fraction
from pathlib import Path
import re

PROTOCOL = "OVERCLOCK-ARMORY 2"
PRESEASON_CREDITS = 240
MODIFIERS = ("HIGH_VEL", "HIGH_IMPACT", "RICOCHET_MOD", "PIERCE")
TRIGGERS = ("TRIG_IMPACT", "TRIG_TIMER", "TRIG_TRAIL")
FLOW_MODULES = ("DUAL_SALVO",)
PLUGINS = MODIFIERS + FLOW_MODULES + TRIGGERS

# Read the same compatibility table the C++ referee includes at compile time.
def _fire_catalog():
    rules = {}
    exceptions = {"DUAL_EXCLUSIVE": set(), "NO_FUSE_CHILD": set(), "TRAIL_REPEAT": set()}
    source = Path(__file__).resolve().parents[1] / "core" / "m2_fire_catalog.inc"
    for line in source.read_text(encoding="utf-8").splitlines():
        match = re.fullmatch(r"\s*(\w+)\(([^)]*)\)\s*(?://.*)?", line)
        if not match:
            continue
        op, args = match[1], [v.strip() for v in match[2].split(",")]
        if op == "FIRE_OPTIONS":
            if len(args) != 9 or not set(args[1:]) <= {"0", "1"}:
                raise ValueError(f"invalid fire catalog row {line}")
            rules[args[0]] = tuple(p for p, enabled in zip(PLUGINS, args[1:]) if enabled == "1")
        elif op in exceptions:
            exceptions[op].add(args[0])
    if len(rules) != 10:
        raise ValueError("incomplete fire catalog")
    return rules, exceptions

FIRE_OPTIONS, FIRE_LIMITS = _fire_catalog()
PAYLOADS = tuple(FIRE_OPTIONS)
MODULES = PAYLOADS + PLUGINS
FRAMES = ("LIGHT_FRAME", "HEAVY_FRAME")
BOOSTERS = ("QUICK_BOOSTER", "ASSAULT_BOOSTER")
CHIPS = ("CQC_CHIP", "NEURAL_CHIP")
MELEES = ("PULSE_BLADE", "PILE_BUNKER", "LASER_WHIP")
PASSIVES = (
    "DIRECT_BOOST", "BLIND_OVERDRIVE", "ASSAULT_ARMOR", "BUCKLER_EX",
    "KV_COMPRESS", "VAMP_SIPHON", "OVERCHARGE_CORE", "EMERGENCY_COOL",
)
CORES = ("FIRE_CONTROL", "CIRCUIT_BREAKER", "RETURN_BEACON", "PARRY_REPLY", "RECON_BEACON")
OS_LIST = CORES + PASSIVES
PAYLOAD_AND_MOD_PRICE = 40
TRIGGER_AND_FLOW_PRICE = 60
FRAME_PRICE = BOOSTER_PRICE = CHIP_PRICE = MELEE_PRICE = 70
OS_PRICE = 80
CORE_PRICE = 100
EXPAND_SLOT_PRICES = {3: 70, 4: 90, 5: 110}
_TRIG_FLOW_SET = frozenset(TRIGGERS + FLOW_MODULES)
_MODULE_SET = frozenset(MODULES)


def module_price(module_id: str) -> int:
    if module_id not in _MODULE_SET:
        raise ValueError(f"unknown module: {module_id}")
    return TRIGGER_AND_FLOW_PRICE if module_id in _TRIG_FLOW_SET else PAYLOAD_AND_MOD_PRICE


def catalog_dict() -> dict[str, Any]:
    return {
        "module_prices": {
            "payload_and_modifier": PAYLOAD_AND_MOD_PRICE,
            "trigger_and_flow": TRIGGER_AND_FLOW_PRICE,
        },
        "frame_price": FRAME_PRICE,
        "booster_price": BOOSTER_PRICE,
        "chip_price": CHIP_PRICE,
        "melee_price": MELEE_PRICE,
        "os_price": OS_PRICE,
        "core_price": CORE_PRICE, "first_core_price": 0,
        "first_frame_booster_chip_price": 0,
        "cores": list(CORES), "passives": list(PASSIVES),
        "fire_options": FIRE_OPTIONS,
        "fire_limits": {k: sorted(v) for k, v in FIRE_LIMITS.items()},
        "expand_slot_prices": {str(k): v for k, v in EXPAND_SLOT_PRICES.items()},
        "frames": list(FRAMES),
        "boosters": list(BOOSTERS),
        "chips": list(CHIPS),
        "modules": list(MODULES),
        "melees": list(MELEES),
        "os_list": list(OS_LIST),
    }


def lint_pipeline(pipeline: list[str]) -> list[str]:
    """Return the first malformed group, using the referee's payload-first grammar."""
    i = 0
    while i < len(pipeline):
        root = pipeline[i]
        i += 1
        if root == "EMPTY":
            continue
        if root not in FIRE_OPTIONS:
            return [f"slot {i}: expected payload, got {root}"]
        if i == len(pipeline) or pipeline[i] not in PLUGINS:
            continue
        plugin = pipeline[i]
        i += 1
        if plugin not in FIRE_OPTIONS[root]:
            return [f"slot {i}: {root} does not support {plugin}"]
        if plugin in MODIFIERS:
            continue
        if i >= len(pipeline) or pipeline[i] not in FIRE_OPTIONS:
            return [f"slot {i}: {plugin} requires a second payload"]
        child = pipeline[i]
        i += 1
        if plugin in TRIGGERS and child in FIRE_LIMITS["NO_FUSE_CHILD"]:
            return [f"{child} cannot be carried by a fuse"]
        if plugin == "DUAL_SALVO" and root == child and child in FIRE_LIMITS["DUAL_EXCLUSIVE"]:
            return [f"dual {child} is unavailable"]
    return []


@dataclass
class PlayerArmoryState:
    player_id: str
    name: str
    credits: int = PRESEASON_CREDITS
    frame: str = FRAMES[0]
    booster: str = BOOSTERS[0]
    chip: str = CHIPS[0]
    melee: str = "PULSE_BLADE"
    os: list[str] = field(default_factory=list)
    slots_cap: int = 3
    pipeline: list[str] = field(default_factory=lambda: ["PULSE_RIFLE", "EMPTY", "EMPTY"])
    inventory: list[str] = field(default_factory=list)
    equipment_owned: list[str] = field(default_factory=lambda: ["PULSE_BLADE"])
    armory_violations: int = 0
    commentary: str = ""

    def to_self_dict(self) -> dict[str, Any]:
        return {
            "frame": self.frame,
            "booster": self.booster,
            "chip": self.chip,
            "melee": self.melee,
            "os": list(self.os),
            "slots_cap": self.slots_cap,
            "pipeline": list(self.pipeline),
            "inventory": list(self.inventory),
            "equipment_owned": list(self.equipment_owned),
        }

    def to_public_loadout(self) -> dict[str, Any]:
        return {
            "frame": self.frame,
            "booster": self.booster,
            "chip": self.chip,
            "melee": self.melee,
            "os": list(self.os),
            "pipeline": list(self.pipeline),
        }

    def to_loadout_line(self, seat: int) -> str:
        os0 = self.os[0] if len(self.os) > 0 else "NONE"
        os1 = self.os[1] if len(self.os) > 1 else "NONE"
        slots = " ".join(self.pipeline)
        return (
            f"LOADOUT {seat} {self.frame} {self.booster} {self.chip} "
            f"{self.melee} {os0} {os1} {self.slots_cap} {slots}"
        )

    def to_dict(self) -> dict[str, Any]:
        return {
            "player_id": self.player_id,
            "name": self.name,
            "credits": self.credits,
            "frame": self.frame,
            "booster": self.booster,
            "chip": self.chip,
            "melee": self.melee,
            "os": list(self.os),
            "slots_cap": self.slots_cap,
            "pipeline": list(self.pipeline),
            "inventory": list(self.inventory),
            "equipment_owned": list(self.equipment_owned),
            "armory_violations": self.armory_violations,
            "commentary": self.commentary,
        }

    @classmethod
    def from_dict(cls, data: dict[str, Any]) -> "PlayerArmoryState":
        return cls(
            player_id=data["player_id"],
            name=data["name"],
            credits=int(data["credits"]),
            frame=data["frame"],
            booster=data["booster"],
            chip=data["chip"],
            melee=data["melee"],
            os=list(data["os"]),
            slots_cap=int(data["slots_cap"]),
            pipeline=list(data["pipeline"]),
            inventory=list(data["inventory"]),
            equipment_owned=list(data.get("equipment_owned", [data["frame"], data["booster"], data["chip"], data["melee"], *data["os"]])),
            armory_violations=int(data.get("armory_violations", 0)),
            commentary=str(data.get("commentary", "")),
        )


def stage_score(wins: int, draws: int, duel_games: int, ffa_score_twice: int, ffa_games: int) -> Fraction:
    if duel_games <= 0 or ffa_games <= 0:
        raise ValueError("both duel and FFA results are required")
    return Fraction(30 * (2*wins + draws), duel_games) + Fraction(40 * ffa_score_twice, 12 * ffa_games)


def compute_midgame_incomes(records: list[dict[str, Any]]) -> dict[str, dict[str, int]]:
    """Allocate on exact 100-point stage scores, rounding only the final amount."""
    scores = {r["player_id"]: Fraction(str(r["stage_score"])) for r in records}
    if not scores:
        return {}
    low, high = min(scores.values()), max(scores.values())
    result = {}
    for pid, score in scores.items():
        amount = 1100 - 540 * (score - low) / max(30, high - low)
        total = 10 * ((amount + 5) // 10)
        result[pid] = {"rank": 1 + sum(s > score for s in scores.values()), "total_new": total}
    return result


class ArmoryWindow:
    """Transactional OVERCLOCK-ARMORY 2 processor with idempotency, 1-retry and fallback."""

    def __init__(self, season_id: str, phase: str, players: dict[str, PlayerArmoryState]):
        if phase not in ("preseason_armory", "midgame_armory"):
            raise ValueError(f"invalid armory phase: {phase}")
        self.season_id = season_id
        self.phase = phase
        self.round = 1 if phase == "preseason_armory" else 4
        self.players = players
        self.locked: set[str] = set()
        self.attempts: dict[str, int] = {pid: 0 for pid in players}
        self._receipts: dict[tuple[str, str, str, str], tuple[str, dict[str, Any]]] = {}

    def build_packet(
        self,
        player_id: str,
        request_id: str,
        first_half_report: dict[str, Any] | None = None,
        all_players_loadouts: list[dict[str, Any]] | None = None,
    ) -> dict[str, Any]:
        player = self.players[player_id]
        return {
            "protocol": PROTOCOL,
            "season_id": self.season_id,
            "player_id": player_id,
            "round": self.round,
            "phase": self.phase,
            "request_id": request_id,
            "credits": player.credits,
            "self": player.to_self_dict(),
            "first_half_report": first_half_report if self.phase == "midgame_armory" else None,
            "catalog": catalog_dict(),
            "all_players_loadouts": list(all_players_loadouts) if all_players_loadouts else [],
        }

    def _canonical(self, payload: Any) -> str:
        return json.dumps(payload, sort_keys=True, ensure_ascii=False, separators=(",", ":"))

    def _make_receipt(
        self,
        player_id: str,
        request_id: str,
        status: str,
        error: tuple[str, str] | None = None,
        warnings: list[str] | None = None,
    ) -> dict[str, Any]:
        rec: dict[str, Any] = {
            "protocol": PROTOCOL,
            "phase": self.phase,
            "round": self.round,
            "request_id": request_id,
            "credits": self.players[player_id].credits,
            "status": status,
        }
        if warnings:
            rec["warnings"] = warnings
        if error:
            rec["error"] = {"code": error[0], "message": error[1]}
        return rec

    def timeout_fallback(self, player_id: str, request_id: str = "timeout") -> dict[str, Any]:
        player = self.players[player_id]
        if player_id not in self.locked:
            player.equipment_owned = sorted(set(player.equipment_owned) | {player.frame, player.booster, player.chip, player.melee})
            player.armory_violations += 1
            self.locked.add(player_id)
        return self._make_receipt(
            player_id, request_id, "fallback",
            error=("DEADLINE_EXCEEDED", "armory window deadline exceeded; kept previous valid loadout"),
        )

    def preview(self, player_id: str, payload: Any) -> dict[str, Any]:
        """Price a draft against the opening account without spending or locking it."""
        if player_id in self.locked:
            return self._make_receipt(player_id, "", "rejected", ("ALREADY_LOCKED", "equipment window is closed"))
        trial = ArmoryWindow(self.season_id, self.phase, {player_id: copy.deepcopy(self.players[player_id])})
        receipt = trial.submit(player_id, payload)
        if receipt["status"] == "accepted":
            receipt["state"] = trial.players[player_id].to_self_dict()
        return receipt

    def submit(self, player_id: str, payload: Any) -> dict[str, Any]:
        if player_id not in self.players:
            raise KeyError(f"unknown player_id: {player_id}")
        req_id = payload.get("request_id", "") if isinstance(payload, dict) else ""
        if not isinstance(req_id, str) or not req_id:
            req_id = f"invalid-{self.attempts[player_id] + 1}"

        cache_key = (self.season_id, self.phase, player_id, req_id)
        canonical = self._canonical(payload)
        if cache_key in self._receipts:
            prev_body, prev_receipt = self._receipts[cache_key]
            if prev_body == canonical:
                return copy.deepcopy(prev_receipt)
            return self._make_receipt(
                player_id, req_id, "rejected",
                error=("DUPLICATE_REQUEST_MISMATCH", "same request_id used with different JSON content"),
            )

        if player_id in self.locked:
            receipt = self._make_receipt(
                player_id, req_id, "rejected",
                error=("ALREADY_LOCKED", "loadout for this armory phase is already locked"),
            )
            self._receipts[cache_key] = (canonical, copy.deepcopy(receipt))
            return receipt

        err = self._validate_and_apply(player_id, payload)
        if err is None:
            self.locked.add(player_id)
            receipt = self._make_receipt(player_id, req_id, "accepted")
            self._receipts[cache_key] = (canonical, copy.deepcopy(receipt))
            return receipt

        self.attempts[player_id] += 1
        if self.attempts[player_id] >= 2:
            self.timeout_fallback(player_id, req_id)
            receipt = self._make_receipt(player_id, req_id, "fallback", error=err)
        else:
            receipt = self._make_receipt(player_id, req_id, "rejected", error=err)
        self._receipts[cache_key] = (canonical, copy.deepcopy(receipt))
        return receipt

    def _validate_and_apply(self, player_id: str, payload: Any) -> tuple[str, str] | None:
        if not isinstance(payload, dict):
            return ("INVALID_FORMAT", "payload must be a JSON object")
        if payload.get("protocol") != PROTOCOL:
            return ("INVALID_PROTOCOL", f"expected protocol {PROTOCOL!r}")
        if payload.get("phase") != self.phase or payload.get("round") != self.round:
            return ("PHASE_MISMATCH", f"expected phase={self.phase}, round={self.round}")
        if payload.get("op") != "submit_loadout":
            return ("INVALID_OP", "expected op='submit_loadout'")
        actions = payload.get("actions")
        new_pipeline = payload.get("new_pipeline")
        commentary = payload.get("commentary", "")
        if not isinstance(actions, list):
            return ("INVALID_ACTIONS", "actions must be a list")
        if not isinstance(new_pipeline, list) or not all(isinstance(s, str) for s in new_pipeline):
            return ("INVALID_PIPELINE", "new_pipeline must be a list of strings")
        if not isinstance(commentary, str):
            return ("INVALID_COMMENTARY", "commentary must be a string")

        cur = self.players[player_id]
        credits = cur.credits
        os_list = list(cur.os)
        owned = set(cur.equipment_owned)
        selected = dict(frame=cur.frame, booster=cur.booster, chip=cur.chip, melee=cur.melee)
        gear = {"frame": FRAMES, "booster": BOOSTERS, "chip": CHIPS, "melee": MELEES}
        slots_cap = cur.slots_cap
        inventory = Counter(cur.inventory)
        equipped_before = Counter(s for s in cur.pipeline if s != "EMPTY")

        for idx, act in enumerate(actions):
            if not isinstance(act, dict) or not isinstance(act.get("op"), str):
                return ("INVALID_ACTION", f"actions[{idx}] must be an object with string op")
            op = act["op"]
            if op == "buy_module":
                mod_id = act.get("id")
                if not isinstance(mod_id, str) or mod_id not in _MODULE_SET:
                    return ("UNKNOWN_MODULE", f"actions[{idx}] unknown module {mod_id!r}")
                cost = module_price(mod_id)
                credits -= cost
                if credits < 0:
                    return ("INSUFFICIENT_CREDITS", f"actions[{idx}] insufficient credits for {mod_id}")
                inventory[mod_id] += 1
            elif op == "sell_inventory":
                mod_id = act.get("id")
                if not isinstance(mod_id, str) or mod_id not in _MODULE_SET:
                    return ("UNKNOWN_MODULE", f"actions[{idx}] unknown module {mod_id!r}")
                if inventory[mod_id] <= 0:
                    return ("NOT_IN_INVENTORY", f"actions[{idx}] {mod_id} not in idle inventory")
                inventory[mod_id] -= 1
                credits += module_price(mod_id) // 2
            elif op == "expand_slots":
                if slots_cap >= 6:
                    return ("MAX_SLOTS", f"actions[{idx}] slots_cap already at maximum 6")
                cost = EXPAND_SLOT_PRICES[slots_cap]
                credits -= cost
                if credits < 0:
                    return ("INSUFFICIENT_CREDITS", f"actions[{idx}] insufficient credits to expand slot")
                slots_cap += 1
            elif op in ("buy_frame", "buy_booster", "buy_chip", "buy_melee"):
                kind, item = op[4:], act.get("id")
                choices = gear[kind]
                if item not in choices:
                    return ("UNKNOWN_HARDWARE", f"invalid {kind}: {item!r}")
                if item not in owned:
                    credits -= FRAME_PRICE if owned.intersection(choices) else 0
                    owned.add(item)
                selected[kind] = item
            elif op == "buy_os":
                item = act.get("id")
                if item not in OS_LIST:
                    return ("UNKNOWN_OS", f"unknown OS {item!r}")
                family = CORES if item in CORES else PASSIVES
                if item not in owned:
                    price = OS_PRICE
                    if item in CORES:
                        price = CORE_PRICE if owned.intersection(CORES) else 0
                    credits -= price
                    owned.add(item)
                os_list = [v for v in os_list if v not in family] + [item]
            elif op == "unequip_os":
                item = act.get("id")
                if item not in os_list:
                    return ("NOT_EQUIPPED", f"OS {item!r} is not equipped")
                os_list.remove(item)
            else:
                return ("UNKNOWN_OP", f"actions[{idx}] unknown op {op!r}")

            if credits < 0:
                return ("INSUFFICIENT_CREDITS", f"actions[{idx}] exceeds available credits")

        if any(selected[k] not in choices for k, choices in gear.items()):
            return ("INVALID_EQUIPMENT", "a contestant must select legal hardware in every slot")
        if (any(item not in OS_LIST for item in os_list)
                or any(sum(item in family for item in os_list) > 1 for family in (CORES, PASSIVES))):
            return ("INVALID_OS", "equip at most one core and one passive")
        errors = lint_pipeline(new_pipeline)
        if errors:
            return ("INVALID_GROUP", errors[0])
        if len(new_pipeline) != slots_cap:
            return ("PIPELINE_LENGTH", f"new_pipeline length {len(new_pipeline)} != slots_cap {slots_cap}")

        pool = equipped_before + inventory
        used = Counter()
        for slot_idx, tok in enumerate(new_pipeline):
            if tok == "EMPTY":
                continue
            if tok not in _MODULE_SET:
                return ("UNKNOWN_MODULE", f"new_pipeline[{slot_idx}] unknown module {tok!r}")
            used[tok] += 1
            if used[tok] > pool[tok]:
                return ("MODULE_NOT_OWNED", f"new_pipeline uses {used[tok]}x {tok}, only own {pool[tok]}")

        if "KV_COMPRESS" in os_list and slots_cap == 6 and new_pipeline[5] != "EMPTY":
            return ("KV_COMPRESS_SLOT_LIMIT", "KV_COMPRESS requires physical slot 6 (index 5) to be EMPTY")

        leftover = pool - used
        cur.credits = credits
        cur.frame, cur.booster, cur.chip, cur.melee = (selected[k] for k in gear)
        cur.equipment_owned = sorted(owned.union(selected.values()))
        cur.os = os_list
        cur.slots_cap = slots_cap
        cur.pipeline = list(new_pipeline)
        cur.inventory = sorted(leftover.elements())
        cur.commentary = commentary
        return None


# Built-in practice plans use the same checkout as an external contestant.
# Fields: frame, booster, chip, melee, core, passive and complete fire groups.
ARCHETYPE_PLANS = {
    "pile": (0, 1, 0, 1, 1, 0, ["SHOTGUN_PELLET", "HIGH_IMPACT"]),
    "ricochet": (0, 0, 0, 0, 3, 3, ["PULSE_RIFLE", "RICOCHET_MOD"]),
    "breach": (1, 1, 0, 1, 1, 1, ["PULSE_RIFLE", "TRIG_IMPACT", "BAZOOKA"]),
    "gravity": (1, 0, 1, 2, 4, 2, ["GRAV_WELL", "TRIG_TIMER", "SHOTGUN_PELLET"]),
    "rail": (1, 0, 1, 0, 0, 6, ["RAIL_BEAM", "PRISM_WALL"]),
    "trail": (1, 1, 1, 0, 2, 5, ["MISSILE", "TRIG_TRAIL", "PROX_MINE"]),
    "missile_well": (0, 0, 1, 2, 4, 3, ["MISSILE", "TRIG_TIMER", "GRAV_WELL"]),
    "econ_comeback": (1, 1, 0, 0, 2, 7, ["PULSE_RIFLE", "MISSILE"]),
}


def plan_deterministic_submission(packet: dict[str, Any], archetype: str) -> dict[str, Any]:
    f, b, c, m, core, passive, group = ARCHETYPE_PLANS[archetype]
    state = packet["self"]
    targets = {"frame": FRAMES[f], "booster": BOOSTERS[b], "chip": CHIPS[c], "melee": MELEES[m]}
    actions = [{"op": "buy_" + k, "id": v} for k, v in targets.items()]
    actions.append({"op": "buy_os", "id": CORES[core]})
    cap = state["slots_cap"]
    pipe = list(group)
    if packet["phase"] == "midgame_armory":
        actions.append({"op": "buy_os", "id": PASSIVES[passive]})
        pipe += ["PULSE_RIFLE", "HIGH_VEL", "BAZOOKA"]
        while cap < len(pipe):
            actions.append({"op": "expand_slots"})
            cap += 1
    available = Counter(state["pipeline"] + state["inventory"])
    for item, count in (Counter(pipe) - available).items():
        actions.extend([{"op": "buy_module", "id": item}] * count)
    return {
        "protocol": PROTOCOL, "phase": packet["phase"], "round": packet["round"],
        "request_id": packet["request_id"], "op": "submit_loadout",
        "actions": actions, "new_pipeline": pipe + ["EMPTY"]*(cap-len(pipe)),
        "commentary": archetype,
    }


def main() -> int:
    """Preview a local entrant's draft with the same pricing as a locked submission."""
    import argparse
    parser = argparse.ArgumentParser(description="配装试算，可输出单个席位的 LOADOUT 行。")
    parser.add_argument("--draft", type=Path, help="试装提交 JSON，以 UTF-8 保存")
    parser.add_argument("--packet", type=Path, help="裁判发放的本阶段机库包；省略时使用赛前 240 CR")
    parser.add_argument("--example", choices=ARCHETYPE_PLANS, help="输出合法的示例提交 JSON")
    parser.add_argument("--line", type=int, choices=range(4), help="仅输出指定席位的裁判 LOADOUT 行")
    parser.add_argument("--catalog", action="store_true", help="打印购装目录和兼容表")
    args = parser.parse_args()
    if args.catalog:
        print(json.dumps(catalog_dict(), indent=2, ensure_ascii=False))
        return 0
    if not args.draft and not args.example:
        parser.error("请选择 --draft、--example 或 --catalog")
    if args.draft and args.example:
        parser.error("--draft 和 --example 只能选一个")
    try:
        if args.packet:
            packet = json.loads(args.packet.read_text(encoding="utf-8-sig"))
            if packet["protocol"] != PROTOCOL:
                raise ValueError("机库包与当前裁判版本不符")
            pid = packet["player_id"]
            state = PlayerArmoryState.from_dict(dict(packet["self"], player_id=pid, name=pid, credits=packet["credits"]))
            win = ArmoryWindow(packet["season_id"], packet["phase"], {pid: state})
        else:
            pid = "practice"
            state = PlayerArmoryState(pid, pid)
            win = ArmoryWindow("practice", "preseason_armory", {pid: state})
            packet = win.build_packet(pid, "draft")
        if args.example and args.line is None:
            print(json.dumps(plan_deterministic_submission(packet, args.example), ensure_ascii=False, indent=2))
            return 0
        req = (plan_deterministic_submission(packet, args.example) if args.example
               else json.loads(args.draft.read_text(encoding="utf-8-sig")))
        result = win.submit(pid, req)
        if result["status"] != "accepted":
            parser.exit(1, json.dumps(result, ensure_ascii=False) + "\n")
        if args.line is not None:
            print(state.to_loadout_line(args.line))
        else:
            print(json.dumps(dict(result, equipment=state.to_self_dict()), indent=2, ensure_ascii=False))
        return 0
    except (KeyError, ValueError, OSError) as exc:
        parser.exit(1, f"试装失败：{exc}\n")


if __name__ == "__main__":
    raise SystemExit(main())
