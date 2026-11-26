"""工位查看官方时钟，并在最后十分钟生成一份完整交卷包。"""
from __future__ import annotations

import argparse
from datetime import datetime, timedelta, timezone
import hashlib
import json
import os
from pathlib import Path
import sys
from uuid import uuid4
import zipfile

PROTOCOL = "OVERCLOCK-WORKSTATION 1"
PHASES = {
    "pre": (30, ("player.cpp", "preseason_loadout.json"), "notes.md"),
    "mid": (40, ("bot_half2.cpp", "armory_submission.json"), "midgame_notes.md"),
}
MAX_FILE = 1024 * 1024
MAX_ARCHIVE = 4 * 1024 * 1024


def instant(value: str) -> datetime:
    result = datetime.fromisoformat(value.replace("Z", "+00:00"))
    if result.tzinfo is None or result.utcoffset() is None:
        raise ValueError("时刻必须包含时区，例如 2026-11-25T14:00:00+08:00")
    return result.astimezone(timezone.utc)


def read_phase(clock: Path, phase: str) -> dict:
    data = json.loads(clock.read_text(encoding="utf-8-sig"))
    if data.get("protocol") != PROTOCOL:
        raise ValueError("clock.json 协议不正确")
    config = data.get("phases", {}).get(phase)
    if not config:
        raise ValueError("主办方尚未公布这一阶段的时钟")
    started = instant(config["start"])
    deadline = instant(config["deadline"])
    if deadline - started != timedelta(minutes=PHASES[phase][0]):
        raise ValueError("阶段时长与规则不一致")
    if instant(config["submit_from"]) != deadline - timedelta(minutes=10):
        raise ValueError("提交窗口必须是阶段最后十分钟")
    return config


def window(config: dict, now: datetime | None = None) -> None:
    current = now or datetime.now(timezone.utc)
    if not instant(config["submit_from"]) <= current < instant(config["deadline"]):
        raise ValueError("当前不在交卷窗口。仅最后十分钟可交，截止时刻起停止接收")


def show(config: dict) -> None:
    now = datetime.now(timezone.utc)
    left = (instant(config["deadline"]) - now).total_seconds()
    print("本机时间", now.astimezone().isoformat(timespec="seconds"))
    for label, key in (("开始", "start"), ("提交开放", "submit_from"), ("截止", "deadline")):
        print(label, instant(config[key]).astimezone().isoformat(timespec="seconds"))
    if left <= 0:
        print("本阶段已截止。")
    elif now < instant(config["start"]):
        print("本阶段尚未开始。")
    elif now < instant(config["submit_from"]):
        wait = (instant(config["submit_from"]) - now).total_seconds()
        print(f"研发中，距开放交卷 {wait / 60:.2f} 分钟，距截止 {left / 60:.2f} 分钟。")
    else:
        print(f"已开放交卷，距截止 {left / 60:.2f} 分钟。")
    print("时钟使用主办方公布的配置，本地打包成功后还须送到主办方并取得接收回执。")


def create_submission(work: Path, clock: Path, phase: str) -> Path:
    config = read_phase(clock, phase)
    window(config)
    names = (*PHASES[phase][1], PHASES[phase][2])
    files = {}
    for name in names:
        path = work / name
        if name == PHASES[phase][2] and not path.exists():
            continue
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"缺少普通提交文件 {name}")
        data = path.read_bytes()
        if not data or len(data) > MAX_FILE:
            raise ValueError(f"{name} 必须非空且不超过 1 MiB")
        data.decode("utf-8-sig")
        files[name] = data
    loadout_name = PHASES[phase][1][1]
    if not isinstance(json.loads(files[loadout_name].decode("utf-8-sig")), dict):
        raise ValueError("配装 JSON 必须是对象")
    manifest = {
        "protocol": PROTOCOL, "phase": phase,
        "clock": {key: config[key] for key in ("start", "submit_from", "deadline")},
        "created_utc": datetime.now(timezone.utc).isoformat(timespec="microseconds"),
        "files": {name: hashlib.sha256(data).hexdigest() for name, data in files.items()},
    }
    outbox = work / "outbox"
    outbox.mkdir(exist_ok=True)
    uid = uuid4().hex
    destination = outbox / f"{phase}-{uid}.zip"
    staging = outbox / f".{uid}.tmp"
    try:
        with zipfile.ZipFile(staging, "x", compression=zipfile.ZIP_DEFLATED) as archive:
            for name, data in files.items():
                archive.writestr(name, data)
            archive.writestr("manifest.json", json.dumps(manifest, ensure_ascii=False, indent=2))
        if staging.stat().st_size > MAX_ARCHIVE:
            raise ValueError("交卷包超过 4 MiB")
        window(config)
        # Creating a hard link publishes the complete ZIP without replacing any version.
        os.link(staging, destination)
    finally:
        staging.unlink(missing_ok=True)
    return destination


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("command", choices=("clock", "submit"))
    parser.add_argument("phase", choices=PHASES)
    parser.add_argument("--work", type=Path, default=Path(__file__).resolve().parent)
    parser.add_argument("--clock", type=Path, help="默认读取工位里的 clock.json")
    args = parser.parse_args()
    work = args.work.resolve()
    clock = args.clock or work / "clock.json"
    try:
        config = read_phase(clock, args.phase)
        if args.command == "clock":
            show(config)
        else:
            result = create_submission(work, clock, args.phase)
            print(result)
            print("已生成本地版本。请在截止前将 ZIP 交给主办方，以主办方接收回执为准。")
        return 0
    except (OSError, ValueError, KeyError, TypeError, UnicodeError, zipfile.BadZipFile) as exc:
        print(f"工位操作失败：{exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.stderr.reconfigure(encoding="utf-8")
    raise SystemExit(main())

