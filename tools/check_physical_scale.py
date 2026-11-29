import configparser
import json
import re
import sys
from pathlib import Path

p = Path(sys.argv[1])
config = configparser.ConfigParser(strict=False)
config.read(p / 'lotdvr.ini', encoding='utf-8-sig')
events = [json.loads(s) for s in (p / 'LOTDVR.trace.jsonl').read_text(encoding='utf-8-sig').splitlines()]
audits = [dict(re.findall(r'(\w+)=([^ ]+)', e['detail'])) for e in events if e.get('event') == 'scale_audit']
assert audits, 'Missing world/model measurements'
for a in audits:
    units = float(a['units_per_m'])
    if config.get('Camera', 'WorldScaleMode', fallback='Auto').lower() == 'auto':
        height = config.getfloat('Camera', 'PlayerHeightCm', fallback=180) * .01
        assert abs(float(a['capsule_height']) / units - height) < .005, 'Avatar height disagrees with world scale'
        if float(a.get('head_above_feet',a['head_above_floor'])) > 0:
            assert 1.1 < float(a.get('head_above_feet',a['head_above_floor'])) / units < 2.15, 'Eye/floor scale is implausible'
    if config.get('Weapon', 'ModelScaleMode', fallback='Physical').lower() == 'physical':
        arm = config.getfloat('Weapon', 'ArmLengthCm', fallback=58) * .01
        assert all(abs(float(a[key]) / units - arm) < .01 for key in ('arm_L', 'arm_R')), 'Arm length disagrees with physical setting'
if config.get('Weapon', 'ModelScaleMode', fallback='Physical').lower() == 'physical':
    for e in events:
        if e.get('event') != 'physical_model_scale':
            continue
        values = dict(re.findall(r'(\w+)=([^ ]+)', e['detail']))
        units = float(audits[-1]['units_per_m'])
        length = float(values['source_length']) * float(values['actor_scale']) * float(values['tool_ratio']) / units
        assert abs(length - float(values['tool_length_cm']) * .01) < .01, 'Real tool vertices disagree with physical setting'
print(f'World/arm/tool physical calibration passed: {len(audits)} bound models')
