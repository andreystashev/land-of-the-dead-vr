from __future__ import annotations
import argparse
from collections import Counter
import json
import math
from pathlib import Path
import statistics


def pos(sample, key):
    item = sample.get(key)
    p = item.get('position') if isinstance(item, dict) else None
    return p if isinstance(p, list) and len(p) == 3 and all(isinstance(x, (int, float)) and math.isfinite(x) for x in p) else None


def p95(values):
    return sorted(values)[min(len(values)-1, int(len(values)*.95))]


def main():
    ap = argparse.ArgumentParser(description='Inspect native VR arm tracking without starting the game.')
    ap.add_argument('path', nargs='?', type=Path)
    ap.add_argument('--check', action='store_true', help='Check a synthetic recording for tracking accuracy.')
    args = ap.parse_args()
    path = args.path
    if path is None:
        files = list(Path.cwd().glob('hands-diagnostics-*.jsonl'))
        if not files:
            ap.error('No hands-diagnostics-*.jsonl files found.')
        path = max(files, key=lambda p: p.stat().st_mtime)
    events, invalid = [], 0
    for line in path.read_text(encoding='utf-8').splitlines():
        try:
            value = json.loads(line)
            if isinstance(value, dict):
                events.append(value)
        except json.JSONDecodeError:
            invalid += 1
    samples = [e for e in events if e.get('event') == 'sample']
    shots = [e for e in events if e.get('event') == 'shot']
    sessions = [e for e in events if e.get('event') == 'session']
    mode = sessions[-1].get('weapon_mode', '?') if sessions else '?'
    palm_mode = bool(sessions and sessions[-1].get('hand_anchor') == 'palm')
    print(f'Recording: {path}\nMode: {mode}\nSamples: {len(samples)}; shots: {len(shots)}; invalid lines: {invalid}')
    print('Meshes:', dict(Counter(e.get('mesh', '?') for e in samples)))
    bound = [e for e in samples if e.get('rig_bound', mode == 'native_bone_ik')]
    print(f'Bound native rig samples: {len(bound)}')
    duration = (max(e.get("tick_ms", 0) for e in samples)-min(e.get("tick_ms", 0) for e in samples))/1000 if samples else 0
    print(f"Recorded sample duration: {duration:.1f} s")
    failed = invalid > 0 or not samples or (args.check and (duration < 25 or len(bound) < 20 or not shots))
    for side in ('left', 'right'):
        tracked = sum(pos(e, side+'_controller') is not None for e in samples)
        print(f'{side} controller valid: {tracked}/{len(samples)}')
        errors = []
        for e in bound:
            if not e.get(side+"_stable", True):
                continue
            c, w = (pos(e, side+'_grip'), pos(e, side+'_palm')) if palm_mode else (pos(e, side+'_controller'), pos(e, side+'_wrist'))
            units = e.get('units_per_meter', 0)
            if c is not None and w is not None and units > 0:
                errors.append(math.dist(c, w)*100/units)
        if errors:
            print(f'{side} '+('palm' if palm_mode else 'wrist')+f' error: median {statistics.median(errors):.3f} cm; p95 {p95(errors):.3f} cm; max {max(errors):.3f} cm')
            if statistics.median(errors) > 5 or p95(errors) > 20:
                failed = True
        elif args.check:
            failed = True
    for side in ('left', 'right'):
        bends = []
        for e in bound:
            if not e.get(side+'_stable', False):
                continue
            wrist, forearm = e.get(side+'_wrist'), e.get(side+'_forearm')
            if not isinstance(wrist, dict) or not isinstance(forearm, dict):
                continue
            a, b = wrist.get('x_axis'), forearm.get('x_axis')
            if not a or not b:
                continue
            norm = math.sqrt(sum(x*x for x in a)*sum(x*x for x in b))
            if norm > .01:
                bends.append(math.degrees(math.acos(max(-1, min(1, sum(x*y for x,y in zip(a,b))/norm)))))
        if bends:
            print(f'{side} wrist bend: median {statistics.median(bends):.2f} deg; max {max(bends):.2f} deg')
    ammo = [(e.get('tick_ms'), e.get('clip_ammo'), e.get('reserve_ammo')) for e in samples if isinstance(e.get('clip_ammo'), int)]
    if ammo:
        refills = sum(b[1]>a[1] and b[2]<a[2] for a,b in zip(ammo,ammo[1:]) if isinstance(a[2],int) and isinstance(b[2],int))
        print(f'Ammo samples: {len(ammo)}; detected clip refills: {refills}; last clip/reserve: {ammo[-1][1]}/{ammo[-1][2]}')
    if palm_mode:
        active = [e for e in bound if e.get('head')]
        synced = sum(bool(e.get('weapon_view_synced')) for e in active)
        print(f'Weapon/world eye camera synchronized: {synced}/{len(active)}')
        if active and synced != len(active):
            failed = True
    angles = []
    for e in bound:
        if not e.get("right_stable", True):
            continue
        controller, muzzle = e.get('right_controller'), e.get('muzzle')
        if not isinstance(controller, dict) or not isinstance(muzzle, dict):
            continue
        rotation, axis = controller.get('rotation_unreal'), muzzle.get('x_axis')
        if not isinstance(rotation, list) or not isinstance(axis, list):
            continue
        pitch, yaw = (rotation[i]*2*math.pi/65536 for i in (0,1))
        desired = (math.cos(pitch)*math.cos(yaw), math.cos(pitch)*math.sin(yaw), math.sin(pitch))
        norm = math.sqrt(sum(x*x for x in axis))
        if norm > .01:
            cosine = sum(a*b for a,b in zip(desired,axis))/norm
            angles.append(math.degrees(math.acos(max(-1, min(1, cosine)))))
    if angles:
        print(f'Muzzle direction error: median {statistics.median(angles):.3f} deg; p95 {p95(angles):.3f} deg; max {max(angles):.3f} deg')
        if statistics.median(angles) > 3:
            failed = True
    if shots:
        print('Shot sources:', dict(Counter(e.get('source', '?') for e in shots)))
    if args.check:
        print('CHECK:', 'FAIL' if failed else 'PASS')
        return int(failed)
    return 0

if __name__ == '__main__':
    raise SystemExit(main())
