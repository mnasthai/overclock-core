"""Run seed-indexed bot matches and keep official results and process diagnostics in JSONL."""
import argparse
import concurrent.futures as cf
import json
import re
import subprocess
import sys
import tempfile
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
ARENA = ROOT / 'arena.exe'
LEGACY_RESULT = re.compile(
    r'RESULT winner=(-?\d+) steps=(\d+) p0_hits=(\d+) p1_hits=(\d+) '
    r'p0_max_us=(\d+) p1_max_us=(\d+) p0_to=(\d+) p1_to=(\d+) '
    r'p0_err="([^"]*)" p1_err="([^"]*)"'
)


def parse_result(stdout, legacy=False, seats=2):
    if not legacy:
        records = [line[7:] for line in stdout.splitlines() if line.startswith('RESULT ')]
        if len(records) != 1:
            raise ValueError('missing or repeated RESULT')
        rec = json.loads(records[0])
        if rec['winner'] not in range(-1, seats) or rec['reason'] not in (
                'HP_KO', 'ABYSS', 'DOUBLE_KO', 'TIME', 'FORFEIT'):
            raise ValueError('invalid match verdict')
        for key in ('ap', 'timeouts', 'exited', 'max_us'):
            if len(rec[key]) != seats:
                raise ValueError(f'invalid seat count in {key}')
        return rec
    match = LEGACY_RESULT.search(stdout)
    if not match:
        raise ValueError('missing legacy RESULT')
    w, steps, h0, h1, m0, m1, t0, t1, e0, e1 = match.groups()
    rec = dict(winner=int(w), steps=int(steps), p0_hits=int(h0), p1_hits=int(h1),
               p0_max_us=int(m0), p1_max_us=int(m1), p0_to=int(t0), p1_to=int(t1))
    if e0:
        rec['p0_err'] = e0
    if e1:
        rec['p1_err'] = e1
    return rec


def run_one(game, seed, players, swapped, replay, legacy, keep_replay, kits=None):
    p0, p1 = players
    rec = dict(game=game, seed=seed, p0=p0.stem, p1=p1.stem, swapped=swapped)
    cmd = [str(ARENA), '--p0', str(p0), '--p1', str(p1), '--seed', str(seed)]
    if legacy:
        cmd.append('--legacy')
    if kits:
        rec['kits'] = list(kits)
        cmd += ['--m2','--kit0',kits[0],'--kit1',kits[1]]
    if replay:
        cmd += ['--replay', str(replay)]
        if keep_replay:
            rec['replay'] = replay.relative_to(ROOT).as_posix() if replay.is_relative_to(ROOT) else str(replay)
    try:
        process = subprocess.run(cmd, cwd=ROOT, capture_output=True, text=True, timeout=120,
                                 encoding='utf-8', errors='replace', check=True)
        rec.update(parse_result(process.stdout, legacy))
    except subprocess.CalledProcessError as exc:
        rec['error'] = f'exit {exc.returncode}: {(exc.stderr or exc.stdout)[-500:]}'
    except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired) as exc:
        rec['error'] = str(exc)
    return rec


def main():
    sys.stdout.reconfigure(encoding='utf-8')
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--p0', required=True)
    ap.add_argument('--p1', required=True)
    ap.add_argument('--games', type=int, default=100, help='number of distinct seeds')
    ap.add_argument('--workers', type=int, default=2)
    ap.add_argument('--seed-base', type=int, default=1)
    ap.add_argument('--swap', action='store_true', help='play each seed again with the seats reversed')
    ap.add_argument('--legacy', action='store_true', help='use the ARENA-REPLAY 1 duel prototype')
    ap.add_argument('--m2', action='store_true', help='use the programmable loadout rules')
    ap.add_argument('--kit0', help='M2 preset for the first bot')
    ap.add_argument('--kit1', help='M2 preset for the second bot')
    ap.add_argument('--out', default='results/results.jsonl')
    ap.add_argument('--replay-dir')
    args = ap.parse_args()
    if (args.m2 and args.legacy) or ((args.kit0 or args.kit1) and not args.m2):
        ap.error('named kits require --m2, which cannot be combined with --legacy')
    kits=(args.kit0 or 'starter',args.kit1 or 'starter') if args.m2 else None
    if (min(args.games, args.workers) < 1 or args.seed_base < 0
            or args.seed_base + args.games - 1 > 0xffffffff):
        ap.error('games and workers must be positive and seeds must fit uint32')
    players = tuple((ROOT / path).resolve() for path in (args.p0, args.p1))
    for path in (ARENA, *players):
        if not path.is_file():
            ap.error(f'找不到 {path}')
    directory = ROOT / args.replay_dir if args.replay_dir else None
    if directory:
        directory.mkdir(parents=True, exist_ok=True)

    results = []
    with tempfile.TemporaryDirectory() as tmp, cf.ThreadPoolExecutor(max_workers=args.workers) as pool:
        pending = []
        for seed in range(args.seed_base, args.seed_base + args.games):
            for swapped in ([False, True] if args.swap else [False]):
                seats = players[::-1] if swapped else players
                game = len(pending)
                replay = None
                if directory:
                    suffix = '_swap' if swapped else ''
                    replay = directory / f'{seats[0].stem}_vs_{seats[1].stem}_s{seed}{suffix}.txt'
                elif args.legacy:
                    replay = Path(tmp) / f'g{game}.txt'
                seat_kits=kits[::-1] if swapped and kits else kits
                pending.append(pool.submit(run_one, game, seed, seats, swapped, replay,
                                           args.legacy, directory is not None, seat_kits))
        for fut in cf.as_completed(pending):
            results.append(fut.result())
    results.sort(key=lambda r: r['game'])
    out = ROOT / args.out
    out.parent.mkdir(parents=True, exist_ok=True)
    with out.open('w', encoding='utf-8', newline='\n') as stream:
        for rec in results:
            print(json.dumps(rec, ensure_ascii=False), file=stream)

    ok = [r for r in results if 'error' not in r]
    win = Counter((1-r['winner'] if r['swapped'] and r['winner'] >= 0 else r['winner']) for r in ok)
    labels=[p.stem for p in players]
    if kits:
        labels=[f'{name} [{kit}]' for name,kit in zip(labels,kits)]
    print(f'{len(ok)} 局有效，{len(results)-len(ok)} 局运行失败')
    print(f'{labels[0]} {win[0]} 胜，{labels[1]} {win[1]} 胜，平 {win[-1]}')
    if ok:
        steps = [r['steps'] for r in ok]
        print(f'平均 {sum(steps)/len(steps):.1f} 步，最短 {min(steps)}，最长 {max(steps)}')
        if not args.legacy:
            exits = sum(sum(r['exited']) for r in ok)
            limits = sum(sum(r['timeouts']) for r in ok)
            forfeits = sum(r['reason']=='FORFEIT' for r in ok)
            print(f'掉线 {exits} 席次，超限 {limits} 步次，判负终局 {forfeits} 局')
    return 0 if len(ok)==len(results) else 1


if __name__ == '__main__':
    sys.exit(main())
