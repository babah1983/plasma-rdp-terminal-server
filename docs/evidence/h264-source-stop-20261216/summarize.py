#!/usr/bin/env python3
"""Read-only reproduction of this 900-second acceptance summary."""
import csv
import datetime as dt
import json
import re
from pathlib import Path
from statistics import median

base = Path(__file__).resolve().parent
rows = list(csv.DictReader((base/'memory.csv').open()))
actions = [json.loads(line) for line in (base/'actions.jsonl').read_text().splitlines()]
events = (base/'capture-events.txt').read_text().splitlines()
summary = {'duration_s': 900, 'common_cuts': sum(a['cut'] for a in actions),
           'individual_b_disconnects': sum(a['label']=='individual-b-ui-disconnected' for a in actions),
           'applied_modes': sum('applied virtual output' in l for l in events),
           'joined_consumers': sum('consumer stopped' in l for l in events),
           'target_not_found_lines': sum('target not found' in l for l in events),
           'collector_errors': len((base/'collector.err').read_text().splitlines()),
           'users': {}}
summary['client_returns'] = 2*summary['common_cuts'] + summary['individual_b_disconnects']
latest = {}
intervals = []
for line in events:
    stamp = dt.datetime.fromisoformat(line.split()[0])
    pid = re.search(r'\[(\d+)\]',line).group(1)
    if 'applied virtual output' in line:
        latest[pid] = stamp
    if 'consumer stopped' in line:
        intervals.append((stamp-latest[pid]).total_seconds()*1000)
summary['applied_mode_to_join_ms'] = {'min': min(intervals), 'median': median(intervals), 'max': max(intervals)}
for user in sorted({r['user'] for r in rows}):
    data = [r for r in rows if r['user']==user]
    times = [float(r['elapsed_s']) for r in data]
    assert times[-1] == 900 and all(b>a for a,b in zip(times,times[1:]))
    result = {'samples': len(data), 'first_utc': data[0]['utc'], 'last_utc': data[-1]['utc'],
              'last_elapsed_s': times[-1], 'max_sample_gap_s': max(b-a for a,b in zip(times,times[1:])),
              'pids': {k: sorted({r[k] for r in data}) for k in ('pid','kate_pid','kwin_pid')},
              'max_threads': max(int(r['threads']) for r in data),
              'max_fds': max(int(r['fds']) for r in data),
              'max_swap_mib': max(int(r['swap_kib']) for r in data)/1024}
    assert all(len(p)==1 for p in result['pids'].values())
    for metric in ('rss_kib','pss_kib','private_dirty_kib'):
        values=[int(r[metric])/1024 for r in data]
        result[metric.removesuffix('_kib')+'_mib']={'first': values[0], 'last': values[-1], 'max': max(values)}
    summary['users'][user]=result
(base/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')
print(json.dumps(summary,indent=2))
