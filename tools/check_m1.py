"""Verify Spec §§2, 5.1, 6 and replay contract §7 through the real referee."""
import argparse
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
from collections import namedtuple
from pathlib import Path

from build import ROOT, find_compiler
from run import parse_result

Unit = namedtuple('Unit', 'seat alive x y vx vy aimx aimy ap attn mode ph pc cast_cd rech_cd qb_cd '
                          'guard_cd melee_cd stagger_t slow_t guard_t qb_iframe seen_t vis_mask')
MatchUnit = namedtuple('MatchUnit', (*Unit._fields, 'seen0', 'seen1', 'seen2', 'seen3',
    'qb_chain_t', 'qb_stage', 'group_mask', 'break_left', 'core_cd', 'beacon_t', 'reply_t',
    'siphon_left', 'scan_t', 'scan0', 'scan1', 'scan2', 'scan3'))
Entity = namedtuple('Entity', 'id owner kind flags x y vx vy r age dist_traveled bounces_left')
Event = namedtuple('Event', 't code actor target entity_id x y dmg imp aux flags source_id')
Frame = namedtuple('Frame', 't wave units entities events')


def check(condition, message):
    if not condition:
        raise AssertionError(message)


def record(lines, tag, cls, extended=None):
    tokens = next(lines).split(' ')
    if extended and len(tokens)==len(extended._fields)+1:
        cls=extended
    check(tokens[0] == tag and len(tokens) == len(cls._fields)+1, f'{tag} field count: {tokens}')
    return cls(*(value if key in ('mode','kind','source_id') else int(value)
                 for key, value in zip(cls._fields, tokens[1:])))


def read_frames(path, engine='overclock-m1'):
    raw = path.read_bytes()
    check(b'\r' not in raw and raw.endswith(b'\n') and not raw.startswith(b'\xef\xbb\xbf'), 'canonical bytes')
    text = raw.decode('utf-8').splitlines()
    check(text[:2] == ['SPELL-ARENA 1','ENGINE '+engine], 'replay version')
    count = {'MODE 0 2': 2, 'MODE 1 4': 4}[text[3]]
    check(count==2 or engine=='overclock-m2', 'four-seat ruleset')
    check(all(line and line.rstrip()==line for line in text), 'empty line / trailing whitespace')
    rows = iter(text[text.index('FRAMES')+1:])
    frames = []
    for line in rows:
        words = line.split(' ')
        if words[0] == 'END':
            check(len(words)==4 and int(words[1])==len(frames)-1 and next(rows,None) is None, 'final END')
            return frames, (int(words[1]), int(words[2]), words[3])
        check(len(words)==5 and words[0]=='S', f'S field count: {line}')
        t, wave, n, k = map(int,words[1:])
        check(t==len(frames) and n>=0 and k>=0, 'contiguous steps and counts')
        units = [record(rows,'U',Unit,MatchUnit if engine=='overclock-m2' else None) for _ in range(count)]
        entities = [record(rows,'P',Entity) for _ in range(n)]
        events = [record(rows,'E',Event) for _ in range(k)]
        check([u.seat for u in units]==list(range(count)) and all(e.t==t for e in events), 'seats / event step')
        for u in units:
            if not u.alive:
                remaining = (u.vx, u.vy, u.ph, u.cast_cd, u.rech_cd, u.qb_cd, u.guard_cd,
                             u.melee_cd, u.stagger_t, u.slow_t, u.guard_t, u.qb_iframe)
                check(u.mode=='FREE' and not any(remaining), f'S{t} P{u.seat} has residual motion or state')
        for e in events:
            if e.code in (10, 11):
                check(e.target in range(count), f'S{t} invalid elimination target')
                u = units[e.target]
                check(not u.alive and (u.x,u.y)==(e.x,e.y), f'S{t} P{u.seat} elimination position')
        ids = [p.id for p in entities]
        check(ids==sorted(set(ids)), 'entity order')
        frames.append(Frame(t, wave, units, entities, events))
    raise AssertionError('missing END')


def documented_example(filename, prefix):
    doc = (ROOT/'docs'/filename).read_text(encoding='utf-8')
    return next(block+'\n' for block in re.findall(r'```text\n(.*?)\n```',doc,re.S)
                if block.startswith(prefix))


def compile_test(cxx, stem, temp):
    out = temp/(stem+'.exe')
    subprocess.run([cxx,'-std=c++17','-O1','-Wall','-static',str(ROOT/'tests'/(stem+'.cpp')),
                    '-o',str(out)],check=True)
    return out


def duel(p0, p1, replay, *extra, env=None):
    cmd = [str(ROOT/'arena.exe'),'--p0',str(p0),'--p1',str(p1),'--seed','7',
           '--replay',str(replay),*map(str,extra)]
    result = subprocess.run(cmd,cwd=ROOT,env=env,timeout=15,capture_output=True,text=True,encoding='utf-8')
    check(result.returncode==0,result.stderr)
    return parse_result(result.stdout)


def map_file(path, name, terrain, spawns):
    rows, cols = len(terrain), len(terrain[0])
    lines = ['CELL 500','NAME '+name,'MODES 0','SPAWN 0 '+spawns,f'GRID {cols} {rows}',
             *terrain,'COLLAPSE',*(['.'*cols]*rows)]
    path.write_text('\n'.join(lines)+'\n',encoding='utf-8',newline='\n')
    return path


def check_fixed(path):
    frames, end = read_frames(path)
    check(end==(127,0,'HP_KO') and len(frames)==128, 'fixed terminal state')
    one = frames[1]
    u, p = one.units[0], one.entities[0]
    check((u.x,u.y,u.attn,p.x,p.y,p.age,p.dist_traveled)==(1380,4000,97,2830,4000,1,1050),'S1')
    fired = [e for frame in frames for e in frame.events if e.code==1]
    hits = [e for frame in frames for e in frame.events if e.code==3]
    check([e.t-1 for e in fired]==[t+b for t in range(0,105,26) for b in (0,4,8)], 'firing steps')
    check([e.aux for e in fired]==[0,1,2]*5 and len(hits)==15, 'three slots, 15 hits')
    for shot,hit in zip(fired,hits):
        check((shot.x,shot.y,hit.x,hit.y)==(1780,4000,3920,4000) and hit.entity_id==shot.entity_id
              and hit.t==shot.t+2 and (hit.dmg,hit.imp)==(4,12),f'pulse {shot.entity_id}')
    for t, ap, attn in [(11,88,64),(37,76,46),(63,64,28),(89,52,10),(115,40,0)]:
        u = frames[t].units[1]
        check((u.ap,u.attn)==(ap,attn), f'S{t} AP/ACS')
    u = frames[115].units[1]
    check((u.mode,u.stagger_t)==('STAGGER',24) and [e.code for e in frames[115].events]==[3,7],'S115 stagger')
    check(frames[120].units[0].mode=='FREE' and frames[120].units[1].stagger_t==19,'S120 QB recovery')
    check([u.x for u in frames[119].units]==[3690,4490], 'QB separation')
    check([(u.x,u.y) for u in frames[127].units]==[(3990,4000),(4790,4000)], 'blade separation at KO')
    direct, dead = frames[127].events
    check((direct.code,direct.source_id,direct.dmg,direct.imp,dead.code,dead.target)==
          (8,'PULSE_BLADE',52,35,11,1) and not frames[127].units[1].alive and frames[127].units[1].ap==0,
          'S127 direct hit and KO')


def check_moving_fall(fixture, replay):
    result = duel(fixture,fixture,replay,'--spawn0',10800,3250,'--spawn1',16000,3250)
    frames, end = read_frames(replay)
    check(end==(1,1,'ABYSS') and result['winner']==1, 'first-step fall on the deck')
    before, after = (frame.units[0] for frame in frames)
    check((before.vx,before.vy,after.x-before.x,after.y-before.y)==(0,0,380,0),
          'fall displacement comes from the last movement step')
    fall, = [e for e in frames[-1].events if e.code==10]
    check((fall.actor,fall.target,fall.x,fall.y)==(-1,0,11180,3250), 'self-fall event and position')
    check(after.ap==100 and after.pc==1 and frames[-1].units[1].alive, 'fall retains resources and slot')


def check_trace(trace, seat, frames):
    count=len(frames[0].units)
    lines = iter(trace.read_text(encoding='utf-8').splitlines())
    for line in lines:
        if line.startswith(f'LOADOUT {count-1} '):
            break
    saw_hidden, saw_lag, saw_visibility_change = False, False, False
    for frame in frames[:-1]:
        if not frame.units[seat].alive:
            break
        seen = frame.units[seat].seen_t
        check(next(lines)==f'OBS {frame.t} {seen} {frame.wave}', f'OBS t={frame.t}')
        for i in range(count):
            extended=isinstance(frame.units[seat], MatchUnit)
            sampled=(getattr(frame.units[seat], f'seen{i}') if extended else frame.t if i==seat else seen)
            hist=frames[sampled]
            u = hist.units[i]
            visible = bool(u.alive and u.vis_mask & (1<<seat))
            if visible:
                expected = [i,1,1,*u[2:Unit._fields.index('seen_t')]]
            else:
                expected = [i,-1 if u.alive else 0,0,*([0]*8),'-',*([0]*11)]
                saw_hidden = True
            if extended:
                expected.extend([sampled, u.qb_chain_t if visible else 0, u.qb_stage if visible else 0])
                expected.extend(u[MatchUnit._fields.index('group_mask'):] if i==seat else [0]*11)
            check(next(lines).split()==['P',*map(str,expected)], f'P{seat} observing {i} at {frame.t}/{seen}')
            if i!=seat:
                saw_visibility_change |= visible!=bool(frame.units[i].vis_mask & (1<<seat))
        expected = sorted([p for p in frame.entities if p.owner==seat]+
                          [p for p in frames[seen].entities if p.owner!=seat], key=lambda p:p.id)
        observer = frame.units[seat]
        if isinstance(observer, MatchUnit) and observer.scan_t >= 0:
            for e in frames[observer.scan_t].events:
                if e.source_id == 'RECON_CONTACT' and e.actor == seat:
                    expected.append(Entity(2_000_000_000 + e.target, seat, 'RECON_CONTACT', e.flags,
                                           e.x, e.y, 0, 0, 0, frame.t - observer.scan_t, 0, 0))
            expected.sort(key=lambda p: p.id)
        check(next(lines)==f'E {len(expected)}','mixed-time entity count')
        for p in expected:
            check(next(lines).split()==list(map(str,p)), 'mixed-time entity record')
        saw_lag |= seen<frame.t
    check(next(lines,None) is None, 'extra observations')
    return saw_hidden,saw_lag,saw_visibility_change


def protocol_cases(probe, temp):
    replay = temp/'wire.txt'
    board = map_file(temp/'flat.txt','replay_fixture',['.'*12]*4,'1.25 0.75 4.75 1.25')

    def play(first, second, steps):
        env = dict(os.environ,M1_PROBE_DIR=str(temp),M1_PROBE_0=first,M1_PROBE_1=second)
        return duel(probe,probe,replay,'--map',board,'--max-steps',steps,'--name0','P0','--name1','P1',env=env)

    play('pulse','idle',1)
    example = documented_example('TERMINOLOGY_AND_VFX.md','SPELL-ARENA 1\nENGINE overclock-m1\nSEED 7')
    check(replay.read_bytes()==example.encode('utf-8'), '§7.4 exact replay bytes')
    play('noise','idle',2)
    wire = documented_example('PIPELINE_AND_ROGUELIKE_SPEC.md','OVERCLOCK 1\nCFG W=6000')
    check((temp/'seat0.txt').read_text(encoding='utf-8')==wire,'§5.1 exact two-step transcript')
    frames,_ = read_frames(replay)
    check_trace(temp/'seat0.txt',0,frames)
    check_trace(temp/'seat1.txt',1,frames)

    terrain = ['.'*48 for _ in range(12)]
    terrain[6]='.'*15+'"' + '.'*32
    board = map_file(temp/'fog.txt','fog_fixture',terrain,'2.0 3.0 7.5 3.0')
    play('burst','reverse',63)
    frames,_ = read_frames(replay)
    check(all(check_trace(temp/'seat0.txt',0,frames)), 'fog reveal/lag crosses historical visibility')
    check(check_trace(temp/'seat1.txt',1,frames)[1], 'delayed second seat')

    play('burst','idle',140)
    frames,_ = read_frames(replay)
    for t in (135,139):
        before = frames[t-1].units[1]
        hits = [(e.code,e.source_id,e.dmg,e.imp) for e in frames[t].events if e.target==1]
        check(before.mode=='STAGGER' and hits==[(3,'PULSE_RIFLE',4,12)]
              and before.ap-frames[t].units[1].ap==4, f'S{t} ranged damage during stagger')

    for modes,expected in [(('exit','idle'),(1,1)),(('exit','exit'),(1,-1)),(('invalid','idle'),(20,1))]:
        result=play(*modes,60)
        frames,end=read_frames(replay)
        check(end==(*expected,'FORFEIT') and result['winner']==end[1],f'forfeit {modes}')
        for seat,mode in enumerate(modes):
            check(bool(frames[-1].units[seat].alive)==(mode=='idle'), 'terminal alive field')
            if mode=='exit': check(result['exited'][seat], 'exit diagnostic')
            if mode=='invalid': check(result['timeouts'][seat]==20, '20 missed deadlines')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--save-replay',type=Path)
    parser.add_argument('--godot',type=Path,help='also check replay loadouts, event holds and fall animation')
    args=parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='arena-m1-check-') as directory:
        temp=Path(directory)
        cxx=find_compiler()
        subprocess.run([str(compile_test(cxx,'m1_rules',temp))],check=True)
        subprocess.run([str(compile_test(cxx,'m1_bot_loadout',temp))],check=True)
        protocol_cases(compile_test(cxx,'m1_wire_probe',temp),temp)
        print('Wire transcripts, visibility/history, ranged hits during stagger and process verdicts passed.',flush=True)
        fixture=ROOT/'bots'/'m1_fixture.exe'
        check_moving_fall(fixture,temp/'fall.txt')
        print('Moving fall replay and terminal fields passed.')
        copies=[temp/'first.txt',temp/'second.txt']
        for copy in copies:
            result=duel(fixture,fixture,copy,'--fixture','--name0','Pulse Pilot','--name1','Target Drone')
            check(result['timeouts']==[0,0] and not any(result['exited']), 'fixed process timing')
            check_fixed(copy)
        data=copies[0].read_bytes()
        check(data==copies[1].read_bytes(),'two independent fixed matches differ')
        print('Fixed input S1..S127 passed. SHA-256',hashlib.sha256(data).hexdigest())
        if args.godot:
            cmd=[str(args.godot),'--headless','--path',str(ROOT/'viewer'),'--log-file',str(temp/'godot.log'),
                 '--',str(copies[0]),'--validate','--audit','--pov','1']
            result=subprocess.run(cmd,text=True,encoding='utf-8',errors='replace',capture_output=True,timeout=30)
            for pattern in ('S115 frame=173..175 hold=3','EV_HIT(4/12), EV_STAGGER(0/0)',
                            'S127 frame=193..','hold=4','EV_DIRECT_HIT(52/35), EV_DEAD(0/0)','END 127 0 HP_KO'):
                check(result.returncode==0 and pattern in result.stdout,'Godot audit: '+pattern)
            print('Godot S115 and S127 event/terminal audit passed.')
            for suite, message in [('m1_view_loadout','M1 LOADOUT checks passed'),
                                   ('m1_fall_view','M1 fall animation checks passed')]:
                cmd = [str(args.godot),'--headless','--path',str(ROOT/'viewer'),
                       '--log-file',str(temp/(suite+'.log')),'--script',str(ROOT/'tests'/(suite+'.gd'))]
                result = subprocess.run(cmd,text=True,encoding='utf-8',errors='replace',capture_output=True,timeout=30)
                check(result.returncode==0 and message in result.stdout, suite+': '+result.stdout+result.stderr)
                print(message+'.')
        if args.save_replay:
            args.save_replay.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(copies[0],args.save_replay)


if __name__=='__main__':
    main()
