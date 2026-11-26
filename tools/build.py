# -*- coding: utf-8 -*-
"""编译裁判和 bots/ 下所有 .cpp。

    python tools/build.py           编译 arena.exe + bots/*.exe
    python tools/build.py --clean   先删旧的 exe

编译器：环境变量 CXX → PATH 里的 g++ → 常见的 w64devkit 位置。
"""
import argparse
import os
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FLAGS = ['-std=c++17', '-O2', '-static', '-Wall']


def find_compiler():
    # 1) 本机固定路径（tools/cxx.txt 一行），2) 环境变量 CXX，3) PATH，4) 常见位置
    cfg = ROOT / 'tools' / 'cxx.txt'
    if cfg.is_file():
        p = cfg.read_text(encoding='utf-8').strip()
        if p and Path(p).is_file():
            return p
    cxx = os.environ.get('CXX')
    if cxx and (shutil.which(cxx) or Path(cxx).is_file()):
        return cxx
    for name in ('g++', 'clang++'):
        p = shutil.which(name)
        if p:
            return p
    for guess in (
        ROOT.parent / 'tools' / 'w64devkit' / 'bin' / 'g++.exe',
        ROOT.parent.parent / 'source' / 'tools' / 'w64devkit' / 'bin' / 'g++.exe',
        Path('C:/w64devkit/bin/g++.exe'),
        Path('C:/msys64/ucrt64/bin/g++.exe'),
    ):
        if guess.is_file():
            return str(guess)
    sys.exit('找不到 C++ 编译器：设 CXX，或把 g++ 放进 PATH')


def compile_one(cxx, src, out):
    out.parent.mkdir(parents=True, exist_ok=True)
    cmd = [cxx, *FLAGS, str(src), '-o', str(out)]
    r = subprocess.run(cmd, capture_output=True, text=True, encoding='utf-8', errors='replace')
    if r.returncode != 0:
        print(f'[失败] {src.name}')
        print(r.stdout[-3000:])
        print(r.stderr[-3000:])
        return False
    print(f'[ok] {out.relative_to(ROOT)}')
    return True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--clean', action='store_true')
    a = ap.parse_args()
    cxx = find_compiler()
    print('编译器:', cxx)
    if a.clean:
        for p in ROOT.glob('*.exe'):
            p.unlink()
        for p in (ROOT / 'bots').glob('*.exe'):
            p.unlink()
    ok = compile_one(cxx, ROOT / 'core' / 'arena.cpp', ROOT / 'arena.exe')
    for src in sorted((ROOT / 'bots').glob('*.cpp')):
        ok = compile_one(cxx, src, src.with_suffix('.exe')) and ok
    print('完成' if ok else '有失败项')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
