"""Verify the pose actually consumed by the private native render path."""
import json
import re
import sys
from pathlib import Path

events = [json.loads(line) for line in (Path(sys.argv[1]) / 'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines()]
samples = [dict(re.findall(r'(\w+)=([^ ]+)', e['detail'])) for e in events if e.get('event') == 'pose_render']
assert len(samples) > 100, 'Too few actual render samples'
assert all(float(s['rendered_error']) < .001 for s in samples), 'Native reevaluation replaced the final display pose'
assert all(s['pose_serial'] == s['render_serial'] and int(s['render_serial']) > 0 for s in samples), 'Weapon used a different/missing frozen render frame'
for phase in ('1', '2'):
    selected = [s for s in samples if s['phase'] == phase]
    assert len(selected) >= 6, f'Missing handoff phase {phase}'
    boundary = [s for s in selected if int(s['age_ms']) <= 32 and int(s['dt_ms']) <= 32]
    assert boundary, 'No closely sampled transition boundary'
    assert max(float(s['angle_deg']) for s in boundary) < 30, 'Rotation snapped at handoff'
    assert max(float(s['step_cm']) for s in boundary) < 20, 'Bones jumped at handoff'
    print(f'phase {phase}: {len(selected)} rendered poses; boundary max {max(float(s["step_cm"]) for s in boundary):.2f} cm / {max(float(s["angle_deg"]) for s in boundary):.2f} degrees')
bindings = [dict(re.findall(r'(\w+)=([^ ]+)', e['detail'])) for e in events if e.get('event') == 'weapon_binding']
assert bindings and all(b['ready_before_first_draw'] == '1' and int(b['binding_ms']) < 100 for b in bindings), 'Delayed or unbound first weapon draw'
assert len(bindings) == 2, f'Unexpected rebind during render gap: {len(bindings)}'
print(f'{len(samples)} final render poses matched; {len(bindings)} weapons bound before first draw')
