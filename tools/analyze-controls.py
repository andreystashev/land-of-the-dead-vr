"""Summarize the latest native/input session without launching the game."""
from collections import Counter
import json
from pathlib import Path
import sys

folder = Path(sys.argv[1]) if len(sys.argv) > 1 else Path.cwd()
trace = folder / 'LOTDVR.trace.jsonl'
events = []
invalid = 0
if trace.exists():
    for line in trace.open(encoding='utf-8', errors='replace'):
        try:
            entry = json.loads(line)
        except json.JSONDecodeError:
            invalid += 1
            continue
        if entry.get('event') == 'start':
            events = []
            invalid = 0
        events.append(entry)
print(f'Directory: {folder}')
print(f'Native events in latest session: {len(events)}; malformed lines: {invalid}')
counts = Counter(e.get('event') for e in events)
for name in ('error', 'initialization_failed', 'native_context', 'video', 'weapon_reload', 'melee_gesture', 'melee_input', 'melee_animation', 'melee_animation_pose', 'weapon_selection', 'weapon_scale', 'native_melee_trace', 'native_melee_assist', 'native_action', 'reload_follow', 'reload_props', 'native_aim', 'render_cost', 'melee_contact', 'native_arms_created', 'native_arms_draw', 'action_prompt', 'ballistic_ray'):
    matching = [e for e in events if e.get('event') == name]
    if len(matching) > 12:
        print(f'{name}: {len(matching)} events; showing last 12')
    for e in matching[-12:]:
        print(f"{name}: {e.get('detail', '')} code={e.get('code', 0)}")
swings = [e for e in events if e.get('event') == 'native_melee' and 'speed_mps=' in e.get('detail', '')]
print(f'Fist motion events: {len(swings)}; damage events: {counts["native_melee_damage"]}')
for e in [*swings[-6:], *[e for e in events if e.get('event') == 'native_melee_damage'][-6:]]:
    print(f"{e.get('event')}: {e.get('detail', '')}")
host = folder / 'LOTDVRHost.log'
if host.exists():
    lines = host.read_text(encoding='utf-8', errors='replace').splitlines()
    selected = [s for s in lines if any(x in s for x in ('Runtime context=', 'Input context=', 'Recenter requested', 'Host error:', 'failed:', 'Stereo stats:', 'Stereo stall:'))]
    print('Latest host state:')
    for line in selected[-12:]:
        print(line)
    if not selected:
        print('No detailed host state recorded yet.')
if any(e.get('event') == 'initialization_failed' for e in events):
    print('RESULT: native hooks did not initialize; inspect the error above.')
elif not events:
    print('RESULT: no native session recorded in this folder.')
else:
    print('These logs report engine/input state; physical contact and headset comfort require an in-game check.')
