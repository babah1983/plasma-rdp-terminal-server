#!/usr/bin/env python3
"""Reproduce summary.json and memory.png from this directory's CSV/events."""
import csv
import datetime as dt
import json
from pathlib import Path
from statistics import median

base = Path(__file__).resolve().parent
rows = list(csv.DictReader((base / 'memory.csv').open()))
actions = [json.loads(x) for x in (base / 'actions.jsonl').read_text().splitlines()]
metrics = ('rss_kib', 'pss_kib', 'private_dirty_kib')
summary = {}
for user in sorted({r['user'] for r in rows}):
    data = [r for r in rows if r['user'] == user]
    times = [float(r['elapsed_s']) for r in data]
    result = {'samples': len(data), 'first_utc': data[0]['utc'],
              'last_utc': data[-1]['utc'], 'last_elapsed_s': times[-1],
              'max_sample_gap_s': max(b-a for a,b in zip(times,times[1:])),
              'pids': {k: sorted({r[k] for r in data}) for k in ('pid','kate_pid','kwin_pid')},
              'max_threads': max(int(r['threads']) for r in data),
              'max_fds': max(int(r['fds']) for r in data),
              'max_swap_mib': max(int(r['swap_kib']) for r in data)/1024}
    for key in metrics:
        vals = [int(r[key])/1024 for r in data]
        warm = [v for t,v in zip(times,vals) if 900 <= t <= 1080]
        final = [v for t,v in zip(times,vals) if 3300 <= t <= 3600.1]
        tail = [(t/60,v) for t,v in zip(times,vals) if 3000 <= t <= 3600.1]
        mx = sum(t for t,v in tail)/len(tail)
        my = sum(v for t,v in tail)/len(tail)
        slope = sum((t-mx)*(v-my) for t,v in tail)/sum((t-mx)**2 for t,v in tail)
        result[key.removesuffix('_kib')+'_mib'] = {
            'first': vals[0], 'last': vals[-1], 'max': max(vals),
            'warm_15_to_18_min_median': median(warm),
            'final_55_to_60_min_median': median(final),
            'median_delta': median(final)-median(warm),
            'last_10_min_ols_mib_per_min': slope}
    summary[user] = result
summary['collector_error_lines'] = len((base/'collector.err').read_text().splitlines())
summary['common_transport_cuts'] = sum(bool(a['cut']) for a in actions)
summary['individual_b_disconnects'] = sum(a['label']=='individual-b-ui-disconnected' for a in actions)
summary['client_transport_interruptions'] = 2*summary['common_transport_cuts'] + summary['individual_b_disconnects']
summary['additional_unplanned_client_returns'] = 2
summary['total_observed_client_returns'] = summary['client_transport_interruptions'] + 2
summary['ui_observation_gap'] = 'Approximately 17:05-17:13 UTC; both clients found disconnected and manually reopened'
summary['comparison_geometry'] = '752x916 for both users'
summary['capture_load'] = 'Konsole watch -n 1 date -u in each Plasma session'
capture = (base/'capture-events.txt').read_text().splitlines()
summary['capture'] = {
    'applied_modes': sum('applied virtual output' in l for l in capture),
    'joined_consumers': sum('consumer stopped' in l for l in capture),
    'target_not_found_lines': sum('target not found' in l for l in capture),
    'health_warning_lines': len((base/'health-warnings.txt').read_text().splitlines())}
(base/'summary.json').write_text(json.dumps(summary,indent=2)+'\n')

import matplotlib
matplotlib.use('Agg')
import matplotlib.pyplot as plt
fig, axes = plt.subplots(3, 1, figsize=(11,9), sharex=True, layout='constrained')
start = dt.datetime.fromisoformat(rows[0]['utc'])
for ax,key,title in zip(axes,metrics,('RSS','PSS','PrivateDirty')):
    for user in sorted({r['user'] for r in rows}):
        data = [r for r in rows if r['user']==user]
        ax.plot([float(r['elapsed_s'])/60 for r in data],
                [int(r[key])/1024 for r in data],label=user,linewidth=1.3)
    for event in actions:
        if event['cut']:
            minute=(dt.datetime.fromisoformat(event['utc'])-start).total_seconds()/60
            ax.axvline(minute,color='grey',linestyle='--',alpha=.5,linewidth=.8)
    ax.axvspan(19,27.2,color='orange',alpha=.08)
    ax.axvspan(15,18,color='green',alpha=.08)
    ax.axvspan(55,60,color='green',alpha=.08)
    ax.set_ylabel(title+' (MiB)')
    ax.grid(alpha=.2)
axes[0].legend(loc='best')
axes[0].set_title('Windows App / H.264 ordered teardown / two sessions / 3600 s\nDashed: broker TCP cut; green: comparison; orange: interrupted UI observation')
axes[-1].set_xlabel('Elapsed time (minutes)')
axes[-1].set_xlim(0,60)
fig.savefig(base/'memory.png',dpi=160)
