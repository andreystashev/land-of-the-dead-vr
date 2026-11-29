import json
import math
import re
import sys
from pathlib import Path

events = [json.loads(s) for s in (Path(sys.argv[1]) / 'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines()]
samples = {}
for e in events:
    if e.get('event') != 'reload_animation_pose':
        continue
    match = re.search(r'generation=(\d+).*left=\(([^)]+)\) right=\(([^)]+)\) weapon=\(([^)]+)\) rotation=\(([^)]+)\)', e['detail'])
    if match:
        samples.setdefault(int(match[1]), []).append(tuple(tuple(map(float, group.split())) for group in match.groups()[1:]))
completed = []
for e in events:
    if e.get('event') == 'reload_animation_end':
        d = dict(re.findall(r'(\w+)=([^ ]+)', e['detail']))
        assert d['timeout'] == '0', 'Reload never completed through the native animation state'
        completed.append(int(d['generation']))
assert len(completed) >= 2, 'Too few full native reloads'
for generation in completed:
    poses = samples.get(generation, [])
    assert len(poses) >= 5, f'No dense samples for reload {generation}'
    relative = [tuple(a - b for a, b in zip(p[0], p[1])) for p in poses]
    travel = max(math.dist(a, b) for a in relative for b in relative)
    angle = max(max(abs((a - b + 32768) % 65536 - 32768) * 360 / 65536 for a, b in zip(x[3], y[3])) for x in poses for y in poses)
    assert travel > 3 and angle > 5, f'Reload {generation} froze the hands or gun'
    print(f'Reload {generation}: native completion; relative left-hand travel={travel:.1f} units, gun rotation={angle:.1f} deg')
rendered = [dict(re.findall(r'(\w+)=([^ ]+)', e['detail'])) for e in events if e.get('event') == 'pose_render']
assert rendered and all(float(s['rendered_error']) < .001 for s in rendered), 'Reload pose overwritten after animation evaluation'
print(f'{len(completed)} complete authored reloads; {len(rendered)} final skeleton poses verified')

follow=[e for e in events if e.get('event')=='reload_follow']
assert len(follow)>=5,'No live reload anchor audits'
for event in follow:
    data=dict(re.findall(r'(\w+)=([^ ]+)',event['detail']))
    assert float(data['position_error_cm'])<.01 and abs(float(data['yaw_error_deg']))<.01,'Reload anchor drifted from live horizontal headset pose'
print(f'{len(follow)} live reload anchors followed the headset without position/yaw drift')
props=[e for e in events if e.get('event')=='native_reload_prop']
if props:
    transitions=[e['detail'] for e in events if e.get('event')=='reload_props']
    assert 'stock ammunition visible during reload' in transitions and transitions[-1]=='idle ammunition hidden','Ammunition props did not return to hidden idle state'
    print(f'{len(props)} ammunition bones restored during reload and hidden again at idle')
