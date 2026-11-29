"""Native private-desktop integration check, never supplies fake collision results."""
import json
import re
import sys
from pathlib import Path

report = Path(sys.argv[1])
events = [json.loads(s) for s in (report / 'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines()]
gestures = [e for e in events if e.get('event') == 'melee_gesture']
assert len(gestures) == 2, f'Expected two deliberate gestures and no gesture during the button animation: {len(gestures)}'
started = next(e['tick_ms'] for e in events if e.get('event') == 'isolated_clock')
assert all(first <= gesture['tick_ms'] - started <= last
           for gesture, (first, last) in zip(gestures, ((3500, 4100), (13200, 13850)))), \
    'Swing audio fired during the shake or outside the deliberate swings'
assert all('sound=1 native_animation=0' in e['detail'] for e in gestures), 'Gesture must play a single stock sound without entering the fire animation/state'
assert all('audio_calls=1' in e['detail'] for e in gestures), 'Native PlaySound must execute once per gesture'
tool = sys.argv[2]
if tool in {'fist', 'kungfu'}:
    expected = 'fists' if tool == 'fist' else tool
    samples = (json.loads(line) for file in report.glob('hands-diagnostics-*.jsonl')
               for line in file.read_text(encoding='utf-8-sig').splitlines())
    assert sum(sample.get('mesh', '').lower() == expected for sample in samples) >= 5, 'Unarmed variant was not equipped'
else:
    calibration = [e for e in events if e.get('event') == 'tool_contact_calibration' and
                   f'mesh={tool} ' in e['detail'].lower()]
    assert calibration and all('valid=1' in e['detail'] for e in calibration), 'Expected measured tool contact geometry'
    poses = [e['detail'] for e in events if e.get('event') == 'tool_grip_pose' and
             f'mesh={tool} ' in e['detail'].lower()]
    assert all(any(f'state={stage} ' in p for p in poses) for stage in ('idle', 'weak', 'strong')), poses[:5]
    errors = [float(p.split('palm_error_cm=')[1].split()[0]) for p in poses]
    assert max(errors) < .5, f'Handle separated from the rendered palm: {max(errors):.2f} cm'
    print(f'{tool}: {len(poses)} rendered grip samples, max palm error {max(errors):.4f} cm')
damage = [(e['tick_ms'], int(match[1]) - int(match[2]))
          for e in events if e.get('event') == 'native_melee_damage'
          and (match := re.search(r'health=(\d+) -> (\d+)', e['detail']))]
losses = [loss for _, loss in damage if loss > 0]
if tool == 'fist':
    # Stock Fists requests one point per hit. This fixture can round it down
    # in the zombie damage rules, so verify the native requests as well.
    log = (report / 'LOTD.log').read_text(encoding='utf-8', errors='replace')
    assert len(re.findall(r'^ScriptLog: 1 Damage caused by:', log, re.M)) >= 4, 'Stock fist damage requests missing'
else:
    assert len(losses) >= 2, f'Expected two real native contact hits, observed damage: {losses}'
contacts=[e for e in events if e.get('event')=='melee_contact']
assert len(contacts)==2, f'Expected two actual physical contacts, observed {len(contacts)}'
for contact in contacts:
    hits = [loss for tick, loss in damage if contact['tick_ms'] <= tick <= contact['tick_ms'] + 100
            and (loss > 0 or tool == 'fist')]
    assert len(hits) == 1, f'Expected one native damage call per physical contact: {hits}'
print('Two physical contacts reached native damage independently of the button attack')
begins = [e for e in events if e.get('event') == 'melee_animation' and 'authored animation:' in e['detail']]
assert len(begins) == 2, 'Expected one weak and one strong button animation'
assert {e['detail'].split()[0] for e in begins} == {'weak', 'strong'}
for begin in begins:
    end = next(e for e in events if e.get('event') == 'melee_animation' and 'animation ended:' in e['detail'] and e['tick_ms'] > begin['tick_ms'])
    assert not any(begin['tick_ms'] <= g['tick_ms'] <= end['tick_ms'] + 240 for g in gestures), 'Gesture overlapped the trigger attack or recovery'
    assert any(begin['tick_ms'] <= tick <= end['tick_ms'] and (loss > 0 or tool == 'fist')
               for tick, loss in damage), \
        f'{begin["detail"]} produced no native damage'
print(f'Hybrid swings: {len(gestures)} single stock sounds; native contact damage={losses}; both button animations, no overlap or repeated contacts')
