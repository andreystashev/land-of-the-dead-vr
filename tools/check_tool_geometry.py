"""Check real software-skinned tool vertices, rather than config/bone scalars."""
import json
import re
import sys
from pathlib import Path

states = {}
for line in (Path(sys.argv[1]) / 'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines():
    event = json.loads(line)
    if event.get('event') != 'tool_geometry':
        continue
    match = re.search(r'state=(\w+) length=([\d.]+) expected=([\d.]+) ratio=([\d.]+)', event['detail'])
    if match:
        state, length, expected, ratio = match.groups()
        states.setdefault(state, []).append(float(ratio))
assert {'idle', 'weak', 'strong'} <= states.keys(), f'Missing geometry states: {states.keys()}'
for state, ratios in states.items():
    assert len(ratios) >= 3, f'Too few {state} geometry samples'
    assert all(abs(ratio - 1) < .005 for ratio in ratios), f'{state} tool scale drift: {min(ratios)}..{max(ratios)}'
    print(f'{state}: {len(ratios)} real vertex measurements; length/expected={min(ratios):.4f}..{max(ratios):.4f}')
