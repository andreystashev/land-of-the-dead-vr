"""Check authored melee motion from the latest native session, without launching LOTD."""
import json
import math
from pathlib import Path
import re
import sys

folder = Path(next((a for a in sys.argv[1:] if not a.startswith('--')), Path.cwd()))
events = []
for line in (folder / 'LOTDVR.trace.jsonl').open(encoding='utf-8', errors='replace'):
    try:
        e = json.loads(line)
    except json.JSONDecodeError:
        continue
    if e.get('event') == 'start':
        events = []
    events.append(e)
passed = True
for mode in ('weak', 'strong'):
    samples = []
    for e in events:
        if e.get('event') != 'melee_animation_pose' or f'mode={mode} ' not in e.get('detail', ''):
            continue
        m = re.search(r'generation=(\d+) control_weight=([\d.]+).*rotation=\(([-\d]+) ([-\d]+) ([-\d]+)\) wristR=\(([-\d.]+) ([-\d.]+) ([-\d.]+)\)', e['detail'])
        if m:
            samples.append((int(m[1]), float(m[2]), tuple(map(int, m.group(3,4,5))), tuple(map(float, m.group(6,7,8)))))
    angular = wrist = 0.0
    for a,b in zip(samples,samples[1:]):
        if a[0] != b[0]:
            continue
        angular = max(angular, max(abs((x-y+32768)%65536-32768)*360/65536 for x,y in zip(a[2],b[2])))
        wrist = max(wrist, math.dist(a[3],b[3]))
    ok = len(samples) >= 6 and all(s[1] == 0 for s in samples) and angular > 5 and wrist > 0.5
    passed &= ok
    print(f'{mode}: samples={len(samples)} max step rotation={angular:.1f} deg wrist={wrist:.2f} units controls_released={all(s[1] == 0 for s in samples)} motion_verified={ok}')
ends = sum(e.get('event') == 'melee_animation' and 'animation ended:' in e.get('detail','') for e in events)
passed &= ends >= 2
print(f'Native animation completion callbacks: {ends}; result={"PASS" if passed else "INCOMPLETE"}')
if '--verify' in sys.argv and not passed:
    sys.exit(1)

damage = []
for e in events:
    if e.get('event') == 'native_melee_damage':
        m = re.search(r'health=(-?\d+) -> (-?\d+)', e.get('detail', ''))
        if m:
            delta = int(m[1])-int(m[2])
            damage.append(delta)
print(f'Native health changes: {damage}')
if '--verify-damage' in sys.argv and not (25 in damage and 50 in damage):
    sys.exit(1)
