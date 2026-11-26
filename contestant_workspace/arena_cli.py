"""Local armory previews, C++ builds and practice matches for OVERCLOCK CORE."""
from __future__ import annotations

import argparse
from collections import Counter
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

from tools.armory import (
    ArmoryWindow, BOOSTERS, CHIPS, CORES, FRAMES, MELEES, MODULES, PASSIVES,
    PROTOCOL, PlayerArmoryState, catalog_dict, lint_pipeline,
)
from tools.build import FLAGS, find_compiler
from tools.run import parse_result


ROOT = Path(__file__).resolve().parent
ARENA = ROOT / "arena.exe"
MAPS = {
    "deck": "arena_01_deck",
    "bridge": "arena_02_abyss_deck",
}
SPARRING = {
    "weak": "sparring_rookie",
    "mid": "sparring_striker",
    "strong": "neural_ace",
}
BALANCED_KIT = "STD_FRAME STD_BOOSTER BALANCED_CHIP PULSE_BLADE NONE NONE 3 PULSE_RIFLE EMPTY EMPTY"


def json_text(value) -> str:
    return json.dumps(value, ensure_ascii=False, indent=2) + "\n"


def read_object(path: Path) -> dict:
    value = json.loads(path.read_text(encoding="utf-8-sig"))
    if not isinstance(value, dict):
        raise ValueError(f"{path} 应为 JSON 对象")
    return value


def require_file(path: Path) -> Path:
    if not path.is_file():
        raise ValueError(f"找不到文件 {path}")
    return path.resolve()


def kit_state(kit: dict, **identity) -> PlayerArmoryState:
    for key, choices in (("frame", FRAMES), ("booster", BOOSTERS), ("chip", CHIPS), ("melee", MELEES)):
        if kit.get(key) not in choices:
            raise ValueError(f"非法配装字段 {key}={kit.get(key)!r}")
    firmware = kit.get("os")
    if (not isinstance(firmware, list) or any(item not in CORES + PASSIVES for item in firmware)
            or any(sum(item in family for item in firmware) > 1 for family in (CORES, PASSIVES))):
        raise ValueError("os 应为数组，最多一枚核心 OS 加一枚被动固件")
    slots = kit.get("pipeline")
    if (not isinstance(slots, list) or not 3 <= len(slots) <= 6
            or any(item not in MODULES + ("EMPTY",) for item in slots)):
        raise ValueError("pipeline 应为 3 至 6 个合法载荷、插件或 EMPTY")
    if kit.get("slots_cap", len(slots)) != len(slots):
        raise ValueError("slots_cap 与 pipeline 长度不一致")
    issues = lint_pipeline(slots)
    if issues:
        raise ValueError("非法火控组：" + issues[0])
    if "KV_COMPRESS" in firmware and len(slots) == 6 and slots[5] != "EMPTY":
        raise ValueError("KV_COMPRESS 要求物理第六槽留空")
    return PlayerArmoryState(**identity, frame=kit["frame"], booster=kit["booster"],
                             chip=kit["chip"], melee=kit["melee"], os=firmware,
                             slots_cap=len(slots), pipeline=slots)


def read_midgame(path: Path) -> tuple[dict, PlayerArmoryState]:
    packet = read_object(path)
    if (packet.get("protocol") != PROTOCOL or packet.get("phase") != "midgame_armory"
            or packet.get("round") != 4 or type(packet.get("credits")) is not int or packet["credits"] < 0
            or not isinstance(packet.get("self"), dict)
            or not all(isinstance(packet.get(k), str) and packet[k]
                       for k in ("player_id", "request_id", "season_id"))):
        raise ValueError("请使用主办方下发的 OVERCLOCK-ARMORY 2 中场包 midgame_armory.json")
    self_kit = packet["self"]
    state = kit_state(self_kit, player_id=packet["player_id"], name=packet["player_id"],
                      credits=packet["credits"])
    for key, choices in (("inventory", MODULES),
                         ("equipment_owned", FRAMES + BOOSTERS + CHIPS + MELEES + CORES + PASSIVES)):
        items = self_kit.get(key)
        if not isinstance(items, list) or any(item not in choices for item in items):
            raise ValueError(f"中场包缺少有效的 self.{key}")
        setattr(state, key, items)
    return packet, state


def preview_loadout(path: Path, packet_path: Path | None) -> tuple[dict, PlayerArmoryState]:
    submission = read_object(path)
    if packet_path is None:
        phase = "preseason_armory"
        if submission.get("phase") == "midgame_armory":
            raise ValueError("中场校验需加 --packet midgame_armory.json，使用结转资产与实际经费")
        season_id = "local-preview"
        state = PlayerArmoryState("local", "选手")
    else:
        packet, state = read_midgame(packet_path)
        phase, season_id = packet["phase"], packet["season_id"]
        for field in ("season_id", "player_id", "request_id"):
            if submission.get(field, packet[field]) != packet[field]:
                raise ValueError(f"提交中的 {field} 与中场包不匹配，请复制中场包中的值")
    if not isinstance(submission.get("request_id"), str) or not submission["request_id"].strip():
        raise ValueError("request_id 应为非空字符串")
    opening_credits = state.credits
    window = ArmoryWindow(season_id, phase, {state.player_id: state})
    # A fresh local transaction applies official pricing and validation and is
    # then discarded. It does not contact the host or consume the real budget.
    receipt = window.submit(state.player_id, submission)
    receipt["scope"] = "local-preview"
    if receipt["status"] == "accepted":
        receipt["opening_credits"] = opening_credits
        receipt["spent_cr"] = receipt["opening_credits"] - receipt["credits"]
        receipt["loadout"] = state.to_public_loadout()
        receipt["inventory"] = state.inventory
        receipt["equipment_owned"] = state.equipment_owned
    return receipt, state


def checked_loadout(path: Path, packet: Path | None) -> tuple[dict, PlayerArmoryState]:
    receipt, state = preview_loadout(path, packet)
    if receipt["status"] != "accepted":
        error = receipt["error"]
        raise ValueError(f"{error['code']}：{error['message']}")
    return receipt, state


def init_midgame(args) -> int:
    packet, state = read_midgame(args.packet)
    source = Path("player.cpp")
    destination = Path("bot_half2.cpp")
    loadout = Path("armory_submission.json")
    existing = [path.name for path in (destination, loadout) if path.exists()]
    if existing:
        raise ValueError("已存在中场草稿，未重新生成：" + "、".join(existing))
    old_source = require_file(source).read_bytes()
    payload = {k: packet[k] for k in ("protocol", "phase", "round", "request_id", "season_id", "player_id")}
    payload.update(op="submit_loadout", actions=[], new_pipeline=state.pipeline,
                   commentary="从上半场合法配装起步。")
    created = []
    try:
        with destination.open("xb") as stream:
            created.append(destination)
            stream.write(old_source)
        with loadout.open("x", encoding="utf-8", newline="\n") as stream:
            created.append(loadout)
            stream.write(json_text(payload))
    except OSError:
        for path in created:
            path.unlink()
        raise
    print(f"已在当前目录生成 {destination} 和 {loadout}，开账余额 {state.credits} CR。")
    return 0


def compiler_path(explicit: str | None) -> str:
    if explicit:
        return explicit
    try:
        return find_compiler()
    except SystemExit as exc:
        raise ValueError(f"{exc}。也可用 --cxx 指定 g++.exe 的路径。") from None


def compiler_argument(path: Path, cwd: Path) -> str:
    try:
        return os.path.relpath(path, cwd)
    except ValueError:  # Windows paths on separate drives cannot be relative.
        return str(path)


def compile_bot(args) -> int:
    source = require_file(args.source)
    if source.suffix.lower() != ".cpp":
        raise ValueError("请输入 .cpp 源文件")
    target = (args.output or source.with_suffix(".exe")).resolve()
    if target.suffix.lower() != ".exe":
        raise ValueError("编译输出须使用 .exe 扩展名")
    target.parent.mkdir(parents=True, exist_ok=True)
    cxx = compiler_path(args.cxx)
    compiler = require_file(Path(shutil.which(cxx) or cxx))
    # Some MinGW distributions need the driver's DLL directory when spawning
    # cc1plus. Relative temporary paths also support locale-specific home paths.
    environ = os.environ.copy()
    environ["PATH"] = str(compiler.parent) + os.pathsep + environ.get("PATH", "")
    environ.update(TEMP=".", TMP=".", TMPDIR=".")
    with tempfile.TemporaryDirectory(prefix="oc-build-", dir=target.parent) as tmp:
        cwd = Path(tmp)
        candidate = cwd / "candidate.exe"
        cmd = [str(compiler), *FLAGS, "-I", compiler_argument(ROOT / "bots", cwd),
               compiler_argument(source, cwd), "-o", candidate.name]
        process = subprocess.run(cmd, cwd=cwd, env=environ, capture_output=True, encoding="utf-8", errors="replace",
                                 timeout=120)
        if process.returncode != 0:
            raise ValueError(f"编译失败（{process.returncode}）\n{process.stdout}{process.stderr}")
        if process.stderr:
            print(process.stderr, end="", file=sys.stderr)
        candidate.replace(target)
    print(f"已编译 {target}")
    return 0


def read_rival(args) -> PlayerArmoryState | None:
    if not args.rival_bot and not (args.rival_loadout or args.rival_id):
        return None
    if not args.rival_bot or not (args.rival_loadout or args.rival_id):
        raise ValueError("自建对手需同时提供 --rival-bot 与 --rival-loadout 或 --rival-id")
    if args.rival_loadout:
        value = read_object(args.rival_loadout)
        value = value.get("loadout", value)
    else:
        if not args.packet:
            raise ValueError("--rival-id 需要 --packet midgame_armory.json")
        packet, _ = read_midgame(args.packet)
        others = packet.get("all_players_loadouts", [])
        if not isinstance(others, list):
            raise ValueError("中场包 all_players_loadouts 应为数组")
        value = next((x.get("loadout") for x in others
                      if isinstance(x, dict) and x.get("player_id") == args.rival_id), None)
    if not isinstance(value, dict):
        raise ValueError("找不到对手公开配装，或 loadout 不是 JSON 对象")
    return kit_state(value, player_id="rival", name="自建对手")


def roles_at_seats(opponents: list[str], seat: int) -> list[str]:
    roles = ["you", *opponents]
    return roles[-seat:] + roles[:-seat] if seat else roles


def play_one(arena_map: Path, seed: int, roles: list[str], programs: dict[str, Path],
             builds: dict[str, PlayerArmoryState], replay: Path, steps: int) -> dict:
    commands = [str(ARENA), "--m2", "--map", str(arena_map), "--seed", str(seed), "--seed-spawns",
                "--max-steps", str(steps), "--replay", str(replay)]
    loadouts = []
    for seat, role in enumerate(roles):
        commands.extend((f"--p{seat}", str(programs[role]), f"--name{seat}", role))
        if role in builds:
            loadouts.append(builds[role].to_loadout_line(seat))
        else:
            loadouts.append(f"LOADOUT {seat} {BALANCED_KIT}")
            commands.append(f"--sparring{seat}")
    with tempfile.TemporaryDirectory(prefix="oc-loadout-") as tmp:
        loadout_path = Path(tmp) / "loadouts.txt"
        loadout_path.write_text("\n".join(loadouts) + "\n", encoding="utf-8")
        commands.extend(("--loadouts", str(loadout_path)))
        process = subprocess.run(commands, cwd=ROOT, capture_output=True, encoding="utf-8", errors="replace",
                                 timeout=150)
    if process.returncode != 0:
        raise ValueError(f"裁判未完成（{process.returncode}）\n{process.stderr or process.stdout}")
    result = parse_result(process.stdout, seats=len(roles))
    final_line = f"END {result['steps']} {result['winner']} {result['reason']}"
    if not replay.is_file() or not replay.read_text(encoding="utf-8").rstrip().endswith("\n" + final_line):
        raise ValueError(f"裁判结果与回放结尾不一致：{replay}")
    return result


def match_note(result: dict, own_seat: int, mode: str) -> str:
    if mode == "ffa":
        return f"{result['ffa_score_twice'][own_seat] / 2:g} 分，{result['kills'][own_seat]} 击杀"
    if result["winner"] == own_seat:
        return "胜"
    return "平" if result["winner"] == -1 else "负"


def practice(args) -> int:
    require_file(ARENA)
    if not 1 <= args.steps <= 1200:
        raise ValueError("--steps 须在 1 至 1200 之间")
    if args.games < 1 or args.seed < 0 or args.seed + args.games - 1 > 0xFFFFFFFF:
        raise ValueError("--games 须为正整数，种子范围须落在 0 至 4294967295")
    receipt, self_build = checked_loadout(args.loadout, args.packet)
    rival = read_rival(args)
    opponents = [args.opponent] if args.command == "duel" else list(SPARRING)
    if rival:
        opponents[0] = "rival"
    seats = range(len(opponents) + 1)
    if args.seat is not None:
        seats = (args.seat,)
    programs = {"you": require_file(args.bot)}
    builds = {"you": self_build}
    if rival:
        programs["rival"] = require_file(args.rival_bot)
        builds["rival"] = rival
    for tier in opponents:
        if tier in SPARRING:
            programs[tier] = require_file(ROOT / "bots" / f"{SPARRING[tier]}.exe")
    arena_map = require_file(ROOT / "maps" / f"{MAPS[args.map]}.txt")
    if args.output:
        directory = args.output.resolve()
        directory.mkdir(parents=True, exist_ok=False)
    else:
        home = ROOT / "runs"
        home.mkdir(exist_ok=True)
        directory = Path(tempfile.mkdtemp(prefix=f"{args.command}-{args.map}-", dir=home))
    print(f"训练输出 {directory}", flush=True)
    diagnostics = Counter()
    run_info = {
        "scope": "local-practice", "mode": args.command, "map": MAPS[args.map],
        "seed_start": args.seed, "seed_count": args.games, "selected_seats": list(seats),
        "max_steps": args.steps, "programs": {k: str(v) for k, v in programs.items()},
        "program_sha256": {k: hashlib.sha256(v.read_bytes()).hexdigest() for k, v in programs.items()},
        "submission": str(args.loadout.resolve()), "armory": receipt,
        "loadouts": {role: build.to_public_loadout() for role, build in builds.items()},
    }
    (directory / "run.json").write_text(json_text(run_info), encoding="utf-8")
    with (directory / "matches.jsonl").open("x", encoding="utf-8", newline="\n") as stream:
        for seed in range(args.seed, args.seed + args.games):
            for seat in seats:
                replay = directory / f"seed-{seed}-seat-{seat}.txt"
                roles = roles_at_seats(opponents, seat)
                result = play_one(arena_map, seed, roles, programs, builds, replay, args.steps)
                label = match_note(result, seat, args.command)
                diagnostics["games"] += 1
                diagnostics["own_timeouts"] += result["timeouts"][seat]
                diagnostics["own_exits"] += int(result["exited"][seat])
                if args.command == "ffa":
                    diagnostics["own_points_twice"] += result["ffa_score_twice"][seat]
                    diagnostics["own_kills"] += result["kills"][seat]
                else:
                    diagnostics[{"胜": "wins", "平": "draws", "负": "losses"}[label]] += 1
                print(json.dumps(dict(result, map=MAPS[args.map], mode=args.command, seed=seed,
                                      roles=roles, own_seat=seat, replay=replay.name,
                                      match_seconds=round(result["steps"] / 20, 2)), ensure_ascii=False),
                      file=stream, flush=True)
                print(f"{replay.name}  {label}  {result['steps'] / 20:.2f} 秒  "
                      f"{result['reason']}  我方超时 {result['timeouts'][seat]}  "
                      f"掉线 {int(result['exited'][seat])}", flush=True)
    (directory / "summary.json").write_text(json_text(dict(diagnostics)), encoding="utf-8")
    if diagnostics["own_timeouts"] or diagnostics["own_exits"]:
        print("我方出现超时或掉线，请查看 matches.jsonl 和对应回放。", file=sys.stderr)
        return 1
    return 0


def check(args) -> int:
    receipt, _ = preview_loadout(args.loadout, args.packet)
    output = json_text(receipt)
    if args.output:
        with args.output.open("x", encoding="utf-8", newline="\n") as stream:
            stream.write(output)
    print(output, end="")
    return 0 if receipt["status"] == "accepted" else 1


def main() -> int:
    parser = argparse.ArgumentParser(description="《超频核心》工位本地工具")
    sub = parser.add_subparsers(dest="command", required=True)
    catalog = sub.add_parser("catalog", help="打印裁判同源的装备 ID、费用和火控兼容表")
    catalog.set_defaults(handler=lambda _: print(json_text(catalog_dict()), end="") or 0)
    validator = sub.add_parser("check", help="校验配装并报告开账余额、净花费和结余")
    validator.add_argument("loadout", type=Path)
    validator.add_argument("--packet", type=Path, help="中场主办方发的 midgame_armory.json")
    validator.add_argument("-o", "--output", type=Path, help="另存本地校验 JSON，可作假想对手配装")
    validator.set_defaults(handler=check)
    build = sub.add_parser("build", help="将你的 C++17 源文件编译成 Windows Bot")
    build.add_argument("source", type=Path)
    build.add_argument("-o", "--output", type=Path)
    build.add_argument("--cxx", help="覆盖 g++.exe 路径")
    build.set_defaults(handler=compile_bot)
    mid = sub.add_parser("init-mid", help="从 player.cpp 和真实中场包另存两份中场草稿")
    mid.add_argument("--packet", required=True, type=Path)
    mid.set_defaults(handler=init_midgame)
    for mode, size in (("duel", 2), ("ffa", 4)):
        play = sub.add_parser(mode, help="公开图单挑训练" if mode == "duel" else "公开图四人混战训练")
        play.add_argument("--bot", required=True, type=Path)
        play.add_argument("--loadout", required=True, type=Path)
        play.add_argument("--packet", type=Path, help="中场主办方发的 midgame_armory.json")
        play.add_argument("--map", choices=tuple(MAPS), default="deck")
        if mode == "duel":
            play.add_argument("--opponent", choices=tuple(SPARRING), default="weak")
        play.add_argument("--games", type=int, default=1, help="不同种子的数量，每个种子默认遍历所有座位")
        play.add_argument("--seed", type=int, default=1, help="种子起始值")
        play.add_argument("--seat", type=int, choices=range(size), help="只测试这个座位（从 0 开始）")
        play.add_argument("--steps", type=int, default=1200, help="单局步数上限，20 步等于 1 秒")
        play.add_argument("-o", "--output", type=Path, help="训练输出目录，必须尚不存在")
        play.add_argument("--rival-bot", type=Path, help="自建的假想对手或旧版程序")
        kit = play.add_mutually_exclusive_group()
        kit.add_argument("--rival-loadout", type=Path, help="公开配装对象 JSON 或 check 的输出 JSON")
        kit.add_argument("--rival-id", help="中场包 all_players_loadouts 中的 player_id")
        play.set_defaults(handler=practice)
    args = parser.parse_args()
    try:
        return args.handler(args)
    except (OSError, ValueError, KeyError, TypeError, subprocess.SubprocessError) as exc:
        print(f"本地工具失败：{exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    raise SystemExit(main())

