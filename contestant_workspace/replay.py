"""Read an M2 replay or save an annotated, self-contained clip for the editor."""
import argparse
import gzip
import hashlib
import io
import json
import sys
import tempfile
import uuid
import zipfile
from pathlib import Path


ROOT = Path(__file__).resolve().parent
EVENTS = {1: "发射", 2: "急推", 3: "命中", 4: "反弹", 5: "格挡", 6: "破盾",
          7: "失衡", 8: "失衡直击", 9: "引信触发", 10: "落坑", 11: "出局", 12: "塌陷",
          13: "武器效果位置", 14: "机制触发"}


def inspect(path, seat, start, end):
    raw = path.read_bytes()
    compressed = raw.startswith(b"\x1f\x8b")
    stream = gzip.GzipFile(fileobj=io.BytesIO(raw)) if compressed else io.BytesIO(raw)
    meta, players, events = {}, {}, []
    with io.TextIOWrapper(stream, encoding="utf-8-sig") as lines:
        if lines.readline().strip() != "SPELL-ARENA 1":
            raise ValueError("回放首行应为 SPELL-ARENA 1")
        for line in lines:
            fields = line.split()
            if not fields:
                continue
            tag = fields[0]
            if tag == "ENGINE":
                meta["engine"] = fields[1]
            elif tag == "MAP":
                meta["map"] = fields[1]
            elif tag == "SEED":
                meta["seed"] = int(fields[1])
            elif tag == "MODE":
                meta["seats"] = int(fields[2])
            elif tag == "PLAYER":
                players[int(fields[1])] = " ".join(fields[3:])
            elif tag == "END":
                meta.update(last_step=int(fields[1]), winner=int(fields[2]), reason=fields[3])
            elif tag == "E":
                tick, code, actor, target = map(int, fields[1:5])
                if tick < start or (end is not None and tick > end):
                    continue
                if seat is None or seat in (actor, target) or code == 12:
                    events.append((tick, code, actor, target, int(fields[8]), int(fields[9]), fields[12]))
    if (meta.get("engine") != "overclock-m2" or meta.get("seats") not in (2, 4)
            or not {"last_step", "seed", "map"} <= meta.keys()):
        raise ValueError("需要一份包含 END 结算行的本期完整 M2 回放")
    if seat is not None and seat not in range(meta["seats"]):
        raise ValueError("该回放没有这一席")
    if start < 0 or start > meta["last_step"] or (end is not None and not start <= end <= meta["last_step"]):
        raise ValueError(f"步数范围须落在 0 至 {meta['last_step']} 之内，且起点不晚于终点")
    meta.update(players=players, replay_sha256=hashlib.sha256(raw).hexdigest(),
                source_file=path.name)
    return raw, compressed, meta, events


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    subs = parser.add_subparsers(dest="command", required=True)
    for command in ("events", "clip"):
        p = subs.add_parser(command)
        p.add_argument("replay", type=Path)
        p.add_argument("--seat", type=int, required=command == "clip")
        p.add_argument("--from-step", type=int, default=0)
        p.add_argument("--to-step", type=int, required=command == "clip")
        if command == "clip":
            p.add_argument("--stage", choices=("pre", "mid"), required=True)
            p.add_argument("--version", required=True, help="对应的本地策略版本或正式对局编号")
            p.add_argument("--title", required=True, help="建议剪辑标题")
            p.add_argument("--comment", required=True, help="观众能看到什么，它支持或推翻了哪项判断")
    args = parser.parse_args()
    raw, compressed, meta, events = inspect(args.replay, args.seat, args.from_step, args.to_step)
    print(f"{meta['map']} | seed {meta['seed']} | {meta['seats']} 席 | "
          f"{meta['last_step']/20:.2f}s | winner={meta['winner']} {meta['reason']}")
    if args.command == "events":
        for step, code, actor, target, damage, impact, source in events:
            print(f"{step:4d}  {step/20:5.2f}s  {EVENTS.get(code, str(code))}  "
                  f"actor={actor} target={target} dmg={damage} imp={impact} {source}")
        return
    if not all(s.strip() for s in (args.version, args.title, args.comment)):
        raise ValueError("请写明版本、片段标题和给观众的说明")
    meta.update(stage=args.stage, seat=args.seat, from_step=args.from_step, to_step=args.to_step,
                from_seconds=args.from_step / 20, to_seconds=args.to_step / 20,
                version=args.version, title=args.title, comment=args.comment)
    folder = ROOT / "media" / args.stage
    folder.mkdir(parents=True, exist_ok=True)
    clip = folder / f"seed{meta['seed']}-p{args.seat}-s{args.from_step}-{uuid.uuid4().hex[:10]}.zip"
    replay_name = "replay.txt.gz" if compressed else "replay.txt"
    with tempfile.TemporaryDirectory(dir=folder) as tmp:
        draft = Path(tmp) / "clip.zip"
        with zipfile.ZipFile(draft, "w", zipfile.ZIP_DEFLATED) as archive:
            archive.writestr(replay_name, raw)
            archive.writestr("clip.json", json.dumps(meta, ensure_ascii=False, indent=2))
        draft.replace(clip)
    print(f"剪辑素材  {clip.relative_to(ROOT)}  | {args.from_step/20:.2f}–{args.to_step/20:.2f}s")


if __name__ == "__main__":
    try:
        main()
    except (OSError, UnicodeError, ValueError, IndexError, EOFError) as exc:
        print(f"无法处理回放：{exc}", file=sys.stderr)
        sys.exit(1)
