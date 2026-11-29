"""Checks native rendered muzzle, controller aim and real UE2 trace endpoints."""
import json,math,re,sys
from pathlib import Path
p=Path(sys.argv[1])
events=[json.loads(s) for s in (p/'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines()]
samples=[json.loads(s) for f in p.glob('hands-diagnostics-*.jsonl') for s in f.read_text(encoding='utf-8-sig').splitlines()]
def axis(rot):
    pitch,yaw=rot[0]*math.pi/32768,rot[1]*math.pi/32768
    return math.cos(pitch)*math.cos(yaw),math.cos(pitch)*math.sin(yaw),math.sin(pitch)
def angle(a,b):
    dot=sum(x*y for x,y in zip(a,b));norm=math.sqrt(sum(x*x for x in a)*sum(x*x for x in b))
    return math.degrees(math.acos(max(-1,min(1,dot/norm))))
poses=[s for s in samples if s.get('event')=='sample' and s.get('right_stable') and s.get('muzzle') and s.get('right_controller')]
assert len(poses)>=6,'No stable moving firearm poses'
if len(sys.argv)>2:poses=[s for s in poses if s['mesh']==sys.argv[2]]
assert len(poses)>=6,'Requested firearm has too few stable poses'
angles=[angle(axis(s['right_controller']['rotation_unreal']),s['muzzle']['x_axis']) for s in poses]
assert max(angles)<.25,f'Gun barrel diverged from controller aim: {max(angles):.4f} deg'
meshes=sorted(set(s['mesh'] for s in poses))
if len(sys.argv)>2:assert sys.argv[2] in meshes,f'Requested weapon not equipped: {meshes}'
projection=[e for e in events if e.get('event')=='reticle_projection']
if projection:
    assert len(projection)>=10,'No dense reticle projection audit'
    for row in projection:
        data=dict(re.findall(r'(\w+)=([^ ]+)',row['detail']))
        assert data['eye']=='1','Accurate reticle appeared in the wrong eye'
        assert data['render_serial']==data['muzzle_serial'],'Reticle used a previous render pose'
    reticle_result=f'{len(projection)} fresh right-eye reticles'
else:
    paired={}
    for event in events:
        if event.get('event')=='stock_reticle':
            eye,pair,tile=event['detail'].split(maxsplit=2)
            paired.setdefault(pair, {}).setdefault(eye, set()).add(tile)
    matched=[p for p in paired.values() if p.keys()=={'eye=0','eye=1'} and p['eye=0']==p['eye=1']]
    assert len(matched)>=5,'Stock reticle tile and material must be the same in both eyes'
    reticle_result=f'{len(matched)} pairs with identical stock reticle tiles'
zero=False;errors=[]
for e in events:
    if e.get('event')=='isolated_ray':zero='begin' in e['detail']
    elif zero and e.get('event')=='ballistic_ray':
        m=re.search(r'origin=\(([^)]+)\) end=\(([^)]+)\) yaw=([-\d]+) pitch=([-\d]+)',e['detail'])
        assert m,'Missing native trace endpoint'
        start,end=[tuple(map(float,x.split())) for x in m.groups()[:2]]
        errors.append(angle(tuple(b-a for a,b in zip(start,end)),axis([int(m[4]),int(m[3]),0])))
assert len(errors)>=3,'Too few native zero-spread traces'
assert max(errors)<.03,f'Native bullet deviates from the displayed barrel: {max(errors):.5f} deg'
print(f'{meshes}: {len(poses)} moving poses; barrel/aim max={max(angles):.5f} deg; {len(errors)} zero-spread native rays max={max(errors):.5f} deg; {reticle_result}')
