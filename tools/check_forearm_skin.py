"""Verify the native twist-bone chain follows the tracked forearm before skinning."""
import json
import re
import sys
from pathlib import Path

events = [json.loads(s) for s in (Path(sys.argv[1]) / 'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines()]
samples = [dict(re.findall(r'(\w+)=([^ ]+)', e['detail'])) for e in events if e.get('event') == 'forearm_skin']
assert {s['side'] for s in samples} == {'0', '1'}, 'Missing forearm skin audit for either arm'
assert all(int(s['helpers']) == 2 for s in samples), 'Missing native ForeTwist/ForeTwist1 bones'
error = max(float(s['position_error']) for s in samples)
assert error < .05, f'Twist-bone chain detached from the forearm: {error} units'
print(f'{len(samples)} forearm skin samples, both twist chains; maximum placement error={error:.5f} units')
