"""Deterministic 48kHz stereo procedural audio synthesizer synced to SPELL-ARENA 1 video frames."""
from __future__ import annotations

import argparse
import array
import math
import struct
import wave
from pathlib import Path
from typing import Any

SAMPLE_RATE = 48000
STEP_RATE = 20
HOLD_FRAMES = {6: 2, 7: 3, 8: 4}
SFX_BANK_DIR = Path(__file__).resolve().parents[1] / "viewer" / "assets" / "sfx"
_SAMPLE_CACHE: dict[str, list[float] | None] = {}


def _load_sample(name: str, pitch: float = 1.0) -> list[float] | None:
    if name not in _SAMPLE_CACHE:
        path = SFX_BANK_DIR / f"{name}.wav"
        if not path.is_file():
            _SAMPLE_CACHE[name] = None
        else:
            with wave.open(str(path), "rb") as wf:
                raw = wf.readframes(wf.getnframes())
            pcm = array.array("h")
            pcm.frombytes(raw)
            ch = wf.getnchannels()
            if ch > 1:
                mono = [pcm[i] / 32768.0 for i in range(0, len(pcm), ch)]
            else:
                mono = [x / 32768.0 for x in pcm]
            _SAMPLE_CACHE[name] = mono
    base = _SAMPLE_CACHE[name]
    if base is None:
        return None
    if abs(pitch - 1.0) < 1e-3 or len(base) < 4:
        return base
    out_len = max(1, int(len(base) / pitch))
    out = [0.0] * out_len
    last = len(base) - 1
    for i in range(out_len):
        pos = i * pitch
        idx = int(pos)
        if idx >= last:
            out[i] = base[last]
        else:
            frac = pos - idx
            out[i] = base[idx] * (1.0 - frac) + base[idx + 1] * frac
    return out


def _pitch_jitter(seed: int, spread: float = 0.06) -> float:
    return 1.0 + _hash_float(seed * 7919 + 17) * spread


def _hash_float(seed: int) -> float:
    x = (seed * 1103515245 + 12345) & 0x7FFFFFFF
    x ^= (x >> 13)
    x = (x * 1274126177) & 0x7FFFFFFF
    return (x / 1073741823.5) - 1.0


def _compute_timeline(snapshots: list[dict[str, Any]], fps: int, intro_frames: int) -> tuple[list[int], int]:
    """Mirror viewer/m1_view.gd setup() exactly so every SFX hits on the exact rendered video frame."""
    first_frames: list[int] = []
    total = intro_frames
    last_idx = len(snapshots) - 1
    for snap in snapshots:
        first_frames.append(total)
        hold = 0
        for ev in snap["events"]:
            hold = max(hold, HOLD_FRAMES.get(ev["code"], 0))
        step = snap["step"]
        begin = math.ceil(step * fps / STEP_RATE)
        finish = math.ceil((step + 1) * fps / STEP_RATE)
        is_last = step == last_idx
        count = hold if hold > 0 else (finish - begin)
        if is_last:
            count += math.ceil(fps * 1.4)
        total += count
    return first_frames, total


def parse_replay_for_audio(replay_path: Path) -> dict[str, Any]:
    """Parse minimal fields needed for audio synthesis from a SPELL-ARENA 1 replay."""
    field_w = 24000.0
    seat_count = 2
    boosters: list[str] = []
    melees: list[str] = []
    snapshots: list[dict[str, Any]] = []
    cur: dict[str, Any] | None = None
    winner = -1
    reason = "TIME"

    with replay_path.open("r", encoding="utf-8") as stream:
        header = stream.readline().strip()
        if header != "SPELL-ARENA 1":
            raise ValueError(f"unsupported replay header: {header!r}")
        for raw in stream:
            line = raw.strip()
            if not line:
                continue
            parts = line.split()
            tag = parts[0]
            if tag == "MODE":
                seat_count = int(parts[2])
                boosters = ["STD_BOOSTER"] * seat_count
                melees = ["PULSE_BLADE"] * seat_count
            elif tag == "CFG":
                for kv in parts[1:]:
                    if kv.startswith("W="):
                        field_w = float(kv.split("=", 1)[1])
            elif tag == "LOADOUT":
                seat = int(parts[1])
                if len(parts) >= 9 and parts[2].endswith("_FRAME"):
                    boosters[seat] = parts[3]
                    melees[seat] = parts[5]
                elif len(parts) >= 6:
                    melees[seat] = parts[2]
            elif tag == "S":
                cur = {"step": int(parts[1]), "wave": int(parts[2]), "events": [], "units": []}
                snapshots.append(cur)
            elif tag == "U" and cur is not None:
                cur["units"].append({
                    "seat": int(parts[1]),
                    "alive": int(parts[2]),
                    "x": float(parts[3]),
                    "mode": parts[11],
                    "ph": int(parts[12]),
                })
            elif tag == "E" and cur is not None:
                cur["events"].append({
                    "step": int(parts[1]),
                    "code": int(parts[2]),
                    "actor": int(parts[3]),
                    "target": int(parts[4]),
                    "x": float(parts[6]),
                    "dmg": int(parts[8]),
                    "imp": int(parts[9]),
                    "aux": int(parts[10]),
                    "flags": int(parts[11]),
                    "source": parts[12],
                })
            elif tag == "END":
                winner = int(parts[2])
                reason = parts[3]

    return {
        "field_w": field_w,
        "seat_count": seat_count,
        "boosters": boosters,
        "melees": melees,
        "snapshots": snapshots,
        "winner": winner,
        "reason": reason,
    }


class StereoMixer:
    def __init__(self, total_samples: int):
        self.n = total_samples
        self.left = array.array("f", [0.0]) * total_samples
        self.right = array.array("f", [0.0]) * total_samples

    def mix_mono(self, start_sample: int, samples: list[float], gain: float = 1.0, pan: float = 0.0) -> None:
        """Mix mono samples into stereo buffer with equal-power panning (-1..+1)."""
        pan = max(-0.85, min(0.85, pan))
        angle = (pan + 1.0) * (math.pi * 0.25)
        gl = gain * math.cos(angle)
        gr = gain * math.sin(angle)
        end = min(self.n, start_sample + len(samples))
        if end <= 0 or start_sample >= self.n:
            return
        i0 = max(0, start_sample)
        offset = i0 - start_sample
        left = self.left
        right = self.right
        for i in range(i0, end):
            v = samples[i - i0 + offset]
            left[i] += v * gl
            right[i] += v * gr

    def write_wav(self, out_path: Path) -> None:
        """Apply gentle soft-clipping limiter and write 16-bit stereo PCM WAV."""
        pcm = array.array("h")
        pcm.extend([0] * (self.n * 2))
        left = self.left
        right = self.right
        for i in range(self.n):
            l = math.tanh(left[i] * 0.92)
            r = math.tanh(right[i] * 0.92)
            pcm[i * 2] = int(max(-32767, min(32767, l * 32000.0)))
            pcm[i * 2 + 1] = int(max(-32767, min(32767, r * 32000.0)))
        out_path.parent.mkdir(parents=True, exist_ok=True)
        with wave.open(str(out_path), "wb") as wf:
            wf.setnchannels(2)
            wf.setsampwidth(2)
            wf.setframerate(SAMPLE_RATE)
            wf.writeframes(pcm.tobytes())


# ---------------- Procedural Cyber-Mech DSP Voices ----------------

def _sfx_tone_sweep(dur: float, f0: float, f1: float, wave_type: str = "sine", decay: float = 6.0,
                    noise: float = 0.0, seed: int = 1) -> list[float]:
    n = max(1, int(dur * SAMPLE_RATE))
    out = [0.0] * n
    phase = 0.0
    lp = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        u = i / n
        freq = f0 * ((f1 / max(1.0, f0)) ** u) if f0 > 0 and f1 > 0 else f0 + (f1 - f0) * u
        phase += 2.0 * math.pi * freq / SAMPLE_RATE
        attack = min(1.0, t / 0.003)
        env = attack * math.exp(-decay * u)
        if wave_type == "sine":
            sig = math.sin(phase)
        elif wave_type == "saw":
            sig = 2.0 * ((phase / (2.0 * math.pi)) % 1.0) - 1.0
        elif wave_type == "square":
            sig = 1.0 if math.sin(phase) >= 0.0 else -1.0
        else:
            sig = math.sin(phase) + 0.45 * math.sin(phase * 2.03)
        if noise > 0.0:
            raw = _hash_float(seed * 7919 + i)
            lp = lp * 0.72 + raw * 0.28
            sig = sig * (1.0 - noise) + lp * noise * 1.8
        out[i] = sig * env
    return out


def _sfx_fire(source: str, flags: int, seed: int) -> tuple[list[float], float]:
    if source == "PULSE_RIFLE":
        s = _sfx_tone_sweep(0.085, 2200.0, 480.0, "saw", decay=7.5, noise=0.18, seed=seed)
        gain = 0.24
    elif source == "SHOTGUN_PELLET":
        s = _sfx_tone_sweep(0.14, 340.0, 58.0, "square", decay=6.0, noise=0.58, seed=seed)
        gain = 0.36
    elif source == "BAZOOKA":
        s = _sfx_tone_sweep(0.26, 210.0, 38.0, "rich", decay=4.8, noise=0.52, seed=seed)
        gain = 0.44
    elif source == "RAIL_BEAM":
        n = int(0.32 * SAMPLE_RATE)
        s = [0.0] * n
        ph1 = ph2 = 0.0
        for i in range(n):
            u = i / n
            f_hi = 3600.0 * ((220.0 / 3600.0) ** (u ** 0.7))
            f_lo = 150.0 * ((36.0 / 150.0) ** u)
            ph1 += 2.0 * math.pi * f_hi / SAMPLE_RATE
            ph2 += 2.0 * math.pi * f_lo / SAMPLE_RATE
            crack = _hash_float(seed * 997 + i) * math.exp(-18.0 * u)
            s[i] = (0.48 * math.sin(ph1) * math.exp(-5.5 * u) + 0.65 * math.sin(ph2) * math.exp(-3.8 * u) + 0.5 * crack)
        gain = 0.56
    elif source == "MISSILE":
        s = _sfx_tone_sweep(0.16, 760.0, 1450.0, "saw", decay=5.5, noise=0.55, seed=seed)
        gain = 0.22
    elif source == "GRAV_WELL":
        s = _sfx_tone_sweep(0.34, 180.0, 46.0, "rich", decay=3.2, noise=0.15, seed=seed)
        gain = 0.38
    elif source in ("PROX_MINE", "DRONE_POD", "PRISM_WALL"):
        s = _sfx_tone_sweep(0.14, 520.0, 1080.0, "sine", decay=6.0, noise=0.12, seed=seed)
        gain = 0.28
    elif source == "PHASE_ANCHOR":
        s = _sfx_tone_sweep(0.18, 920.0, 2600.0, "sine", decay=5.0, noise=0.10, seed=seed)
        gain = 0.30
    else:
        s = _sfx_tone_sweep(0.10, 1400.0, 420.0, "sine", decay=7.0, noise=0.20, seed=seed)
        gain = 0.24

    if flags & 32:  # OVERCLOCK harmonic screech
        over = _sfx_tone_sweep(len(s) / SAMPLE_RATE, 3200.0, 1100.0, "square", decay=6.0, seed=seed + 31)
        for i in range(min(len(s), len(over))):
            s[i] += over[i] * 0.22
    return s, gain


def _sfx_qb(booster: str, seed: int) -> list[float]:
    dur = 0.16 if booster == "QUICK_BOOSTER" else (0.24 if booster == "ASSAULT_BOOSTER" else 0.19)
    f0 = 620.0 if booster == "QUICK_BOOSTER" else (240.0 if booster == "ASSAULT_BOOSTER" else 380.0)
    f1 = 140.0 if booster == "QUICK_BOOSTER" else (55.0 if booster == "ASSAULT_BOOSTER" else 90.0)
    return _sfx_tone_sweep(dur, f0, f1, "sine", decay=5.2, noise=0.68, seed=seed)


def _sfx_ricochet(seed: int) -> list[float]:
    """Crisp metallic AC6 ricochet 'TING!' ping."""
    n = int(0.18 * SAMPLE_RATE)
    out = [0.0] * n
    f_base = 2700.0 + (_hash_float(seed) * 320.0)
    ph1 = ph2 = 0.0
    for i in range(n):
        u = i / n
        f1 = f_base * (1.0 + 0.12 * u)
        f2 = f_base * 1.51
        ph1 += 2.0 * math.pi * f1 / SAMPLE_RATE
        ph2 += 2.0 * math.pi * f2 / SAMPLE_RATE
        env = min(1.0, i / 40.0) * math.exp(-11.0 * u)
        out[i] = (0.65 * math.sin(ph1) + 0.35 * math.sin(ph2)) * env
    return out


def _sfx_shield_block(seed: int) -> list[float]:
    return _sfx_tone_sweep(0.14, 1550.0, 980.0, "rich", decay=8.5, noise=0.08, seed=seed)


def _sfx_shield_break(seed: int) -> list[float]:
    n = int(0.32 * SAMPLE_RATE)
    out = [0.0] * n
    ph = 0.0
    for i in range(n):
        u = i / n
        freq = 1600.0 * ((140.0 / 1600.0) ** u)
        ph += 2.0 * math.pi * freq / SAMPLE_RATE
        shatter = _hash_float(seed * 131 + i) * math.exp(-7.0 * u)
        out[i] = (0.55 * math.sin(ph) * math.exp(-5.0 * u) + 0.65 * shatter)
    return out


def _sfx_stagger(seed: int) -> list[float]:
    """Signature AC6 ACS Overload alarm + sub-bass surge."""
    n = int(0.55 * SAMPLE_RATE)
    out = [0.0] * n
    ph_sub = ph_alarm = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        u = i / n
        f_sub = 135.0 * ((34.0 / 135.0) ** (u ** 0.65))
        ph_sub += 2.0 * math.pi * f_sub / SAMPLE_RATE
        # Two-pulse high-alert klaxon beep
        pulse = 1.0 if (0.02 <= t <= 0.13 or 0.18 <= t <= 0.30) else 0.0
        f_alarm = 980.0 if t < 0.16 else 1180.0
        ph_alarm += 2.0 * math.pi * f_alarm / SAMPLE_RATE
        crackle = _hash_float(seed * 313 + i) * math.exp(-10.0 * u)
        out[i] = (
            0.78 * math.sin(ph_sub) * math.exp(-3.4 * u)
            + 0.34 * pulse * (0.65 * math.sin(ph_alarm) + 0.35 * math.sin(ph_alarm * 2.0))
            + 0.35 * crackle
        )
    return out


def _sfx_direct_hit(melee_id: str, seed: int) -> list[float]:
    """Massive Pile Bunker / Plasma Blade execution impact."""
    n = int(0.62 * SAMPLE_RATE)
    out = [0.0] * n
    ph_sub = ph_metal = 0.0
    heavy = melee_id == "PILE_BUNKER"
    f_start = 190.0 if heavy else 260.0
    for i in range(n):
        u = i / n
        f_sub = f_start * ((28.0 / f_start) ** (u ** 0.55))
        f_met = (1450.0 if heavy else 2100.0) * ((260.0 / 1800.0) ** u)
        ph_sub += 2.0 * math.pi * f_sub / SAMPLE_RATE
        ph_metal += 2.0 * math.pi * f_met / SAMPLE_RATE
        crunch = _hash_float(seed * 617 + i) * math.exp(-9.0 * u)
        punch = math.tanh(1.8 * math.sin(ph_sub)) * math.exp(-3.0 * u)
        out[i] = 0.85 * punch + 0.42 * math.sin(ph_metal) * math.exp(-6.5 * u) + 0.55 * crunch
    return out


def _sfx_explosion(dur: float, seed: int) -> list[float]:
    return _sfx_tone_sweep(dur, 120.0, 26.0, "rich", decay=3.6, noise=0.72, seed=seed)


def _sfx_fall(seed: int) -> list[float]:
    return _sfx_tone_sweep(0.45, 780.0, 95.0, "sine", decay=3.2, noise=0.22, seed=seed)


def _sfx_intro_sting() -> list[float]:
    n = int(0.75 * SAMPLE_RATE)
    out = [0.0] * n
    ph1 = ph2 = 0.0
    for i in range(n):
        t = i / SAMPLE_RATE
        u = i / n
        f1 = 110.0 * (1.0 + 0.5 * u)
        f2 = 440.0 if t < 0.35 else 660.0
        ph1 += 2.0 * math.pi * f1 / SAMPLE_RATE
        ph2 += 2.0 * math.pi * f2 / SAMPLE_RATE
        env = min(1.0, t / 0.03) * math.exp(-3.2 * u)
        out[i] = (0.55 * math.sin(ph1) + 0.28 * math.sin(ph2)) * env
    return out


def _add_cyber_bed(mixer: StereoMixer, total_frames: int, fps: int, shrink_frame: int) -> None:
    """Subtle dark-cyber rhythmic sub-pulse bed that intensifies when deck collapse begins."""
    bpm = 124.0
    beat_samples = int(SAMPLE_RATE * 60.0 / bpm)
    half_beat = beat_samples // 2
    shrink_sample = int(shrink_frame * SAMPLE_RATE / fps) if shrink_frame >= 0 else mixer.n + 1

    # Low pulsing bass eighth-notes (kept subtle so combat SFX lead the mix).
    notes = (55.0, 55.0, 65.41, 55.0, 73.42, 55.0, 61.74, 49.0)  # A1 minor dark cyber ostinato
    pos = 0
    step_idx = 0
    while pos < mixer.n:
        in_collapse = pos >= shrink_sample
        freq = notes[step_idx % len(notes)] * (1.0 if not in_collapse else 1.12246)  # +2 semitones tension
        dur = 0.14 if not in_collapse else 0.16
        gain = 0.075 if not in_collapse else 0.105
        n = min(int(dur * SAMPLE_RATE), mixer.n - pos)
        ph = 0.0
        for i in range(n):
            u = i / max(1, n)
            ph += 2.0 * math.pi * freq / SAMPLE_RATE
            env = min(1.0, i / 120.0) * math.exp(-4.5 * u)
            sig = (0.75 * math.sin(ph) + 0.25 * math.sin(ph * 2.0)) * env * gain
            mixer.left[pos + i] += sig
            mixer.right[pos + i] += sig
        # Soft hi-hat tick on off-beats once collapse starts
        if in_collapse and (step_idx % 2 == 1):
            hn = min(int(0.035 * SAMPLE_RATE), mixer.n - pos)
            for i in range(hn):
                u = i / max(1, hn)
                tick = _hash_float(step_idx * 919 + i) * math.exp(-14.0 * u) * 0.035
                mixer.left[pos + i] += tick
                mixer.right[pos + i] += tick
        pos += half_beat
        step_idx += 1


def synthesize_replay_audio(
    replay_path: Path,
    wav_path: Path,
    fps: int = 30,
    intro_frames: int = 0,
    include_bgm: bool = True,
    timeline: tuple[list[int], int] | None = None,
) -> dict[str, Any]:
    data = parse_replay_for_audio(replay_path)
    snapshots = data["snapshots"]
    if timeline is not None and len(timeline[0]) == len(snapshots):
        first_frames, total_frames = timeline
    else:
        first_frames, total_frames = _compute_timeline(snapshots, fps, intro_frames)
    total_samples = int(math.ceil(total_frames * SAMPLE_RATE / fps))
    mixer = StereoMixer(total_samples)

    shrink_frame = -1
    for snap in snapshots:
        for ev in snap["events"]:
            if ev["code"] == 12 and shrink_frame < 0:
                shrink_frame = first_frames[snap["step"]]
                break

    if include_bgm:
        _add_cyber_bed(mixer, total_frames, fps, shrink_frame)

    if intro_frames > 0:
        intro_s = _load_sample("intro_deploy") or _sfx_intro_sting()
        mixer.mix_mono(int(0.08 * SAMPLE_RATE), intro_s, gain=0.55, pan=0.0)
        # Staggered air-drop landing thumps matching m4_timeline.gd (-28 + 9 + seat * gap)
        gap = 3.6 if data["seat_count"] <= 2 else 2.6
        for seat in range(data["seat_count"]):
            u_land = (9.0 + seat * gap) / 28.0
            t_sec = u_land * (intro_frames / fps)
            pan = -0.45 + 0.90 * (seat / max(1, data["seat_count"] - 1))
            thump = _load_sample("land_thump", _pitch_jitter(700 + seat, 0.08)) or _sfx_tone_sweep(
                0.16, 150.0, 42.0, "sine", decay=7.0, noise=0.35, seed=700 + seat
            )
            mixer.mix_mono(int(t_sec * SAMPLE_RATE), thump, gain=0.42, pan=pan)

    field_w = max(1.0, data["field_w"])
    sfx_count = 0
    for snap in snapshots:
        step = snap["step"]
        frame_idx = first_frames[step]
        base_sample = int(frame_idx * SAMPLE_RATE / fps)

        # Crisp mechanical charge sound when entering ph == 1 of MELEE
        for u in snap["units"]:
            if u["alive"] and u["mode"] == "MELEE" and u["ph"] == 1:
                pan = (u["x"] / field_w) * 1.4 - 0.7
                melee_id = data["melees"][u["seat"]]
                pitch = 0.86 if melee_id == "PILE_BUNKER" else 1.12
                charge = _load_sample("melee_charge", pitch) or _sfx_tone_sweep(
                    0.26 if melee_id == "PILE_BUNKER" else 0.18,
                    320.0 if melee_id == "PILE_BUNKER" else 520.0,
                    920.0 if melee_id == "PILE_BUNKER" else 1350.0,
                    "sine", decay=2.0, noise=0.12, seed=step * 17 + u["seat"],
                )
                mixer.mix_mono(base_sample, charge, gain=0.45, pan=pan)
                sfx_count += 1

        for idx, ev in enumerate(snap["events"]):
            code = ev["code"]
            pan = (ev["x"] / field_w) * 1.4 - 0.7 if ev["x"] > 0 else 0.0
            seed = step * 97 + code * 31 + idx * 13
            pj = _pitch_jitter(seed, 0.07)
            if code == 1:  # EV_FIRE
                src = ev["source"]
                if src == "RAIL_BEAM":
                    s = _load_sample("fire_rail", pj)
                    g = 0.62
                elif src == "BAZOOKA":
                    s = _load_sample("fire_bazooka", pj)
                    g = 0.56
                elif src == "SHOTGUN_PELLET":
                    s = _load_sample("fire_shotgun", pj)
                    g = 0.44
                elif src == "MISSILE":
                    s = _load_sample("fire_missile", pj)
                    g = 0.42
                elif src in ("GRAV_WELL", "PROX_MINE", "DRONE_POD"):
                    s = _load_sample("fire_grav", pj)
                    g = 0.38
                else:
                    s = _load_sample("fire_pulse", pj)
                    g = 0.34
                if s is None:
                    s, g = _sfx_fire(src, ev["flags"], seed)
                mixer.mix_mono(base_sample, s, gain=g, pan=pan)
            elif code == 2:  # EV_QB
                booster = data["boosters"][ev["actor"]] if 0 <= ev["actor"] < len(data["boosters"]) else "STD_BOOSTER"
                bp = 1.15 if booster == "QUICK_BOOSTER" else (0.85 if booster == "ASSAULT_BOOSTER" else 1.0)
                s = _load_sample("qb_boost", bp * pj) or _sfx_qb(booster, seed)
                mixer.mix_mono(base_sample, s, gain=0.44, pan=pan)
            elif code == 3:  # EV_HIT
                heavy = ev["dmg"] >= 14 or ev["imp"] >= 20
                s = _load_sample("hit_heavy" if heavy else "hit_light", pj)
                if s is None:
                    s = _sfx_tone_sweep(0.11, 240.0, 62.0, "rich", decay=7.5, noise=0.45, seed=seed)
                mixer.mix_mono(base_sample, s, gain=0.52 if heavy else 0.34, pan=pan)
            elif code == 4:  # EV_RICOCHET
                s = _load_sample("ricochet", pj) or _sfx_ricochet(seed)
                mixer.mix_mono(base_sample, s, gain=0.38, pan=pan)
            elif code == 5:  # EV_SHIELD_BLOCK
                s = _load_sample("shield_block", pj) or _sfx_shield_block(seed)
                mixer.mix_mono(base_sample, s, gain=0.48, pan=pan)
            elif code == 6:  # EV_SHIELD_BREAK
                s = _load_sample("shield_break", pj) or _sfx_shield_break(seed)
                mixer.mix_mono(base_sample, s, gain=0.70, pan=pan)
            elif code == 7:  # EV_STAGGER — layered electric overload + urgent alarm!
                s_el = _load_sample("stagger_electric", pj) or _sfx_stagger(seed)
                mixer.mix_mono(base_sample, s_el, gain=0.72, pan=pan * 0.4)
                s_al = _load_sample("stagger_alarm")
                if s_al is not None:
                    mixer.mix_mono(base_sample + int(0.05 * SAMPLE_RATE), s_al, gain=0.42, pan=pan * 0.25)
            elif code == 8:  # EV_DIRECT_HIT — massive layered weapon strike + armor crunch!
                melee_id = data["melees"][ev["actor"]] if 0 <= ev["actor"] < len(data["melees"]) else "PULSE_BLADE"
                key = "direct_bunker" if melee_id == "PILE_BUNKER" else ("direct_whip" if melee_id == "LASER_WHIP" else "direct_blade")
                s_w = _load_sample(key, pj) or _sfx_direct_hit(melee_id, seed)
                mixer.mix_mono(base_sample, s_w, gain=0.82, pan=pan * 0.35)
                s_cr = _load_sample("direct_crunch", pj)
                if s_cr is not None:
                    mixer.mix_mono(base_sample + int(0.025 * SAMPLE_RATE), s_cr, gain=0.68, pan=pan * 0.25)
            elif code == 9:  # EV_TRIGGER
                s = _load_sample("trigger_zap", pj) or _sfx_tone_sweep(0.12, 1100.0, 280.0, "saw", decay=7.0, noise=0.35, seed=seed)
                mixer.mix_mono(base_sample, s, gain=0.36, pan=pan)
            elif code == 10:  # EV_FALL
                s = _load_sample("abyss_fall", pj) or _sfx_fall(seed)
                mixer.mix_mono(base_sample, s, gain=0.62, pan=pan)
            elif code == 11:  # EV_DEAD
                s = _load_sample("ko_explosion", pj) or _sfx_explosion(0.65, seed)
                mixer.mix_mono(base_sample, s, gain=0.85, pan=pan * 0.35)
            elif code == 12:  # EV_SHRINK
                s = _load_sample("wave_collapse", pj) or _sfx_explosion(0.42, seed)
                mixer.mix_mono(base_sample, s, gain=0.72, pan=0.0)
            elif code == 13 and ev["source"] == "PHASE_ANCHOR":
                s = _load_sample("phase_warp", pj) or _sfx_tone_sweep(0.16, 480.0, 1950.0, "sine", decay=5.5, noise=0.15, seed=seed)
                mixer.mix_mono(base_sample, s, gain=0.45, pan=pan)
            else:
                continue
            sfx_count += 1

    mixer.write_wav(wav_path)
    return {
        "total_frames": total_frames,
        "duration_sec": round(total_frames / fps, 3),
        "sfx_events": sfx_count,
        "wav": str(wav_path),
    }


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("replay", type=Path)
    ap.add_argument("output", type=Path)
    ap.add_argument("--fps", type=int, default=30)
    ap.add_argument("--intro-frames", type=int, default=0)
    ap.add_argument("--no-bgm", action="store_true")
    args = ap.parse_args()
    info = synthesize_replay_audio(
        args.replay.resolve(),
        args.output.resolve(),
        fps=args.fps,
        intro_frames=args.intro_frames,
        include_bgm=not args.no_bgm,
    )
    print(f"Synthesized {info['wav']} ({info['duration_sec']}s, {info['sfx_events']} SFX events)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
