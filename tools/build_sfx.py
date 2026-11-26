"""Build the v1.0.0 distribution's alternative SFX from CC0 Kenney audio packs.

The distribution bank is derived from three CC0 1.0 packs by Kenney
(https://kenney.nl): Sci-Fi Sounds, Impact Sounds and Interface Sounds.
CC0 allows commercial use and needs no attribution.

The default output is dist/kenney-sfx. Use --out for a release staging folder.
The local production viewer reads the original sound bank in viewer/assets/sfx.

    # 1) download and unzip the three packs from https://kenney.nl/assets
    # 2) point --src at the folder that contains them (any nesting is fine)
    python tools/build_sfx.py --src sfx_source --ffmpeg ffmpeg

The table below is the whole provenance: game sound -> CC0 source stem, output
length in seconds. Change a stem here and rerun to swap a sound.
"""
from __future__ import annotations

import argparse
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SFX_DST = ROOT / "dist" / "kenney-sfx"

# name -> (source stem, max seconds)
SFX: dict[str, tuple[str, float]] = {
    # 火控
    "fire_pulse": ("laserSmall_002", 0.34),
    "fire_shotgun": ("laserLarge_002", 0.42),
    "fire_bazooka": ("explosionCrunch_001", 0.65),
    "fire_rail": ("laserLarge_001", 0.55),
    "fire_missile": ("thrusterFire_002", 0.55),
    "fire_grav": ("forceField_003", 0.45),
    # 命中 / 近处决
    "hit_light": ("impactGeneric_light_001", 0.14),
    "hit_heavy": ("impactMetal_heavy_001", 0.36),
    "direct_blade": ("impactMetal_medium_003", 0.25),
    "direct_bunker": ("impactMining_000", 0.55),
    "direct_crunch": ("impactPunch_heavy_000", 0.65),
    "direct_whip": ("impactMetal_light_003", 0.48),
    # 护栏 / 位移 / 状态
    "shield_block": ("forceField_000", 0.45),
    "shield_break": ("impactGlass_medium_000", 0.54),
    "melee_charge": ("engineCircular_000", 0.50),
    "phase_warp": ("doorOpen_000", 0.50),
    "qb_boost": ("thrusterFire_001", 0.36),
    "ricochet": ("impactMetal_light_000", 0.32),
    "trigger_zap": ("laserRetro_002", 0.26),
    "stagger_alarm": ("error_005", 0.50),
    "stagger_electric": ("computerNoise_001", 0.72),
    # 场景
    "intro_deploy": ("computerNoise_000", 0.80),
    "ko_explosion": ("lowFrequency_explosion_000", 1.15),
    "abyss_fall": ("doorClose_001", 0.53),
    "wave_collapse": ("explosionCrunch_004", 1.10),
    "land_thump": ("impactSoft_heavy_001", 0.35),
}

# loudness chain matches the rest of the replay mix: -14 LUFS, -1.5 dBTP
CHAIN = "atrim=0:{dur:.3f},afade=t=out:st={fade:.3f}:d=0.06,loudnorm=I=-14:TP=-1.5:LRA=11"


def find_source(src: Path, stem: str) -> Path | None:
    for ext in (".ogg", ".wav", ".mp3", ".flac"):
        for hit in src.rglob(stem + ext):
            return hit
    return None


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--src", type=Path, required=True, help="解压后的 Kenney 音频包目录")
    ap.add_argument("--ffmpeg", default="ffmpeg", help="ffmpeg 可执行文件（默认从 PATH 找）")
    ap.add_argument("--out", type=Path, default=SFX_DST, help="发布替代音效输出目录（默认 dist/kenney-sfx）")
    args = ap.parse_args()

    ff = args.ffmpeg if Path(args.ffmpeg).is_file() else shutil.which(args.ffmpeg)
    if not ff:
        raise SystemExit("找不到 ffmpeg：请安装并加入 PATH，或用 --ffmpeg 指定")
    if not args.src.is_dir():
        raise SystemExit(f"找不到音源目录: {args.src}")

    args.out.mkdir(parents=True, exist_ok=True)
    missing: list[str] = []
    for name, (stem, dur) in SFX.items():
        src = find_source(args.src, stem)
        if src is None:
            missing.append(f"{name} <- {stem}")
            print(f"[MISS] {name}: 找不到 {stem}.*")
            continue
        chain = CHAIN.format(dur=dur, fade=max(0.05, dur - 0.06))
        cmd = [ff, "-hide_banner", "-loglevel", "error", "-y",
               "-i", str(src), "-map_metadata", "-1", "-fflags", "+bitexact",
               "-ac", "1", "-ar", "48000", "-c:a", "pcm_s16le",
               "-af", chain, str(args.out / f"{name}.wav")]
        subprocess.run(cmd, check=True)
        print(f"[ok] {name}.wav <- {src.name} (<= {dur:.2f}s)")

    print(f"完成 {len(SFX) - len(missing)}/{len(SFX)}")
    if missing:
        print("缺失：")
        for m in missing:
            print("  -", m)
        return 1
    return 0


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    raise SystemExit(main())
