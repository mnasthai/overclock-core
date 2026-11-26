"""Render an M1/M2/M3 replay at 720p with Godot Movie Maker, procedural cyber-mech audio and H.264/AAC."""
import argparse
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

from synth_audio import synthesize_replay_audio

ROOT = Path(__file__).resolve().parents[1]
ASSET_ERRORS = ('SCRIPT ERROR:', 'SHADER ERROR:', 'Failed loading resource:', 'Fallback: could not load GLB')
SUBJECT_SHOTS = ('follow', 'first-person')


def executable(value, name, local):
    for candidate in (value, os.environ.get(name.upper()), shutil.which(name), local):
        if candidate and Path(candidate).is_file():
            return str(Path(candidate).resolve())
        if candidate and shutil.which(candidate):
            return shutil.which(candidate)
    raise SystemExit(f'找不到 {name}，请用 --{name} 指定可执行文件')


def _parse_audio_timeline(stdout: str) -> tuple[list[int], int] | None:
    for line in stdout.splitlines():
        if line.startswith('AUDIO_TIMELINE '):
            parts = line.split(' ', 2)
            if len(parts) == 3:
                total_frames = int(parts[1])
                step_frames = [int(x) for x in parts[2].split(',') if x]
                return step_frames, total_frames
    return None


def movie_project(directory: Path, width: int, height: int) -> Path:
    source = ROOT / 'viewer'
    cache = source / '.godot'

    def skip_editor_state(folder, names):
        if Path(folder) == cache:
            return set(names) - {'imported', 'uid_cache.bin', 'global_script_class_cache.cfg', 'extension_list.cfg'}
        # Rendering to a subdirectory of viewer must not copy this job into itself.
        return {directory.name} if Path(folder) == directory.parent else set()

    # Snapshot the runtime files so another editor can keep using the live project.
    project = shutil.copytree(source, directory / 'viewer', ignore=skip_editor_state)
    with (project / 'override.cfg').open('a', encoding='utf-8', newline='\n') as config:
        config.write(f'\n[display]\nwindow/size/window_width_override={width}\nwindow/size/window_height_override={height}\n')
    return project


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('replay', type=Path)
    p.add_argument('output', type=Path)
    p.add_argument('--pov', type=int, choices=range(4))
    p.add_argument('--fps', type=int, default=30)
    p.add_argument('--resolution', default='1280x720', help='output resolution WxH (e.g. 1280x720 or 1920x1080)')
    p.add_argument('--2d', dest='use_2d', action='store_true', help='use legacy 2D tactical renderer instead of M4 Light-3D')
    p.add_argument('--shot', choices=('broadcast', 'tactical', 'duel', *SUBJECT_SHOTS), default='broadcast',
                   help='3D camera framing')
    p.add_argument('--subject', type=int, choices=range(4), help='zero-based pilot seat for follow or first-person')
    p.add_argument('--start', type=float, default=0.0, help='3D capture start in film seconds')
    p.add_argument('--duration', type=float, help='3D capture duration in film seconds')
    p.add_argument('--vox-hold', type=int, default=2, choices=range(1, 5), help='stepped limb cadence (2 = one-on-twos)')
    p.add_argument('--intro', action='store_true', help='prepend 1.5s air-drop / matchup intro')
    p.add_argument('--no-audio', action='store_true', help='omit synthesized stereo audio track')
    p.add_argument('--no-bgm', action='store_true', help='keep SFX only, omit background cyber pulse')
    p.add_argument('--godot')
    p.add_argument('--ffmpeg')
    args = p.parse_args()
    replay, output = args.replay.resolve(), args.output.resolve()
    if output.suffix.lower() != '.mp4' or not replay.is_file():
        p.error('需要已有回放和 .mp4 输出路径')
    if (args.shot in SUBJECT_SHOTS) != (args.subject is not None):
        p.error('--shot follow 和 --shot first-person 需要指定 --subject，其他镜头无需指定')
    has_window = args.start != 0.0 or args.duration is not None
    if args.use_2d and (args.shot != 'broadcast' or has_window):
        p.error('指定镜头或录制范围需要 3D 回放')
    if (args.shot != 'broadcast' or has_window) and not 20 <= args.fps <= 120:
        p.error('--fps 必须在 20 到 120 之间')
    raw_start_frame = args.start * args.fps
    raw_frame_count = args.duration * args.fps if args.duration is not None else None
    if not 0.0 <= raw_start_frame < 2**62:
        p.error('--start 必须为有效的非负秒数')
    if raw_frame_count is not None and not 0.0 < raw_frame_count < 2**62:
        p.error('--duration 必须为有效的正秒数')
    start_frame = round(raw_start_frame)
    frame_count = max(1, round(raw_frame_count)) if raw_frame_count is not None else 0
    size = re.fullmatch(r'([1-9]\d*)x([1-9]\d*)', args.resolution)
    if not size or any(int(value) % 2 for value in size.groups()):
        p.error('H.264 画幅需要两个正偶数，例如 1920x1080')
    width, height = map(int, size.groups())
    godot = executable(args.godot, 'godot', None)
    ffmpeg = executable(args.ffmpeg, 'ffmpeg', None)
    output.parent.mkdir(parents=True, exist_ok=True)
    intro_frames = math.ceil(args.fps * 1.5) if args.intro else 0

    with tempfile.TemporaryDirectory(dir=output.parent, prefix='m1-movie-') as directory:
        temp = Path(directory)
        avi = temp / 'render.avi'
        project = movie_project(temp, width, height)
        engine = [godot, '--path', str(project), '--audio-driver', 'Dummy']
        scene = ['--', str(replay), '--fps', str(args.fps), '--audit']
        if not args.use_2d:
            scene += ['--3d', '--vox-hold', str(args.vox_hold)]
            if args.shot != 'broadcast':
                scene += ['--shot', args.shot]
            if args.subject is not None:
                scene += ['--subject', str(args.subject)]
            if start_frame:
                scene += ['--start-frame', str(start_frame)]
            if frame_count:
                scene += ['--frame-count', str(frame_count)]
        if args.pov is not None:
            scene += ['--pov', str(args.pov)]
        if args.intro:
            scene.append('--intro')
        # A scene that fails to compile never calls quit(). Check it before opening an AVI,
        # and give the engine a time-line bound even if its rendering loop fails.
        probe = subprocess.run(engine + ['--headless', '--quit-after', '1', '--log-file',
                               str(temp / 'preflight.log')] + scene + ['--validate'], cwd=ROOT,
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding='utf-8', errors='replace')
        if probe.returncode or any(s in probe.stdout for s in ASSET_ERRORS) or not re.search(
                r'^(?:SPELL-ARENA 1(?: 3D)? OK:|ARENA-REPLAY 1 OK)', probe.stdout, re.MULTILINE):
            print(probe.stdout, flush=True)
            raise SystemExit('Godot 未通过回放预检，录制未开始')
        limit = []
        timeline = _parse_audio_timeline(probe.stdout)
        if timeline:
            available = timeline[1] - start_frame
            capture_frames = min(available, frame_count) if frame_count else available
            limit = ['--quit-after', str(capture_frames + 2)]
        else:
            if args.shot != 'broadcast' or has_window:
                raise SystemExit('指定镜头或录制范围需要 SPELL-ARENA 3D 回放')
            last = re.search(r'^M[12]_AUDIT S\d+ frame=\d+\.\.(\d+) .* END \d+', probe.stdout, re.MULTILINE)
            if last:
                limit = ['--quit-after', str(int(last[1]) + 3)]
        cmd = engine + ['--log-file', str(temp / 'godot.log'), '--write-movie', str(avi), '--fixed-fps',
                        str(args.fps), '--resolution', args.resolution] + limit + scene
        render = subprocess.run(cmd, cwd=ROOT, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                text=True, encoding='utf-8', errors='replace')
        for line in render.stdout.splitlines():
            if not line.startswith('AUDIO_TIMELINE '):
                print(line, flush=True)
        if render.returncode or any(marker in render.stdout for marker in ASSET_ERRORS) or not avi.is_file():
            raise SystemExit('Godot Movie Maker 导出失败')
        with avi.open('rb') as movie:
            header = movie.read(256)
        avih = header.find(b'avih')
        if avih < 0 or len(header) < avih + 48:
            raise SystemExit('Godot 未写出完整 AVI 主头')
        actual = struct.unpack_from('<II', header, avih + 40)
        if actual != (width, height):
            raise SystemExit(f'Godot 输出 {actual[0]}x{actual[1]}，要求 {width}x{height}')

        wav = None
        if not args.no_audio:
            wav = temp / 'audio.wav'
            exact_timeline = _parse_audio_timeline(render.stdout)
            audio_info = synthesize_replay_audio(
                replay, wav, fps=args.fps, intro_frames=intro_frames,
                include_bgm=not args.no_bgm, timeline=exact_timeline,
            )
            print(f"Audio synthesized: {audio_info['duration_sec']}s, {audio_info['sfx_events']} SFX events", flush=True)

        # Stage the deliverable beside its destination to inherit the project's Windows ACL.
        with tempfile.NamedTemporaryFile(dir=output.parent, prefix=output.stem + '-', suffix='.mp4',
                                         delete=False) as staging:
            mp4 = Path(staging.name)
        try:
            ff_cmd = [ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-i', str(avi)]
            if wav is not None:
                if start_frame:
                    ff_cmd += ['-ss', f'{start_frame / args.fps:.9f}']
                ff_cmd += ['-i', str(wav), '-map', '0:v:0', '-map', '1:a:0',
                           '-c:a', 'aac', '-b:a', '192k', '-shortest']
            else:
                ff_cmd += ['-an']
            ff_cmd += ['-c:v', 'libx264', '-crf', '18', '-pix_fmt', 'yuv420p', '-movflags', '+faststart', str(mp4)]
            subprocess.run(ff_cmd, check=True)
            mp4.replace(output)
        finally:
            mp4.unlink(missing_ok=True)
    print(output)


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    main()
