"""Collect the OS's read-only V3D job diagnostics and reduce them to a budget.

Reads /v1/gpu/jobs (totals, job classes, recent-job trace) several times and
reports deltas between the first and last snapshot. Times are software-observed
intervals between polls/IRQs, not GPU timestamps. BO sharing is reported as a
count: it neither proves nor rules out a data dependency.
"""
import argparse
import importlib.util
import json
import os
from pathlib import Path
import sys
import time

ROOT = Path(__file__).resolve().parents[1]
GATES = ('disjoint', 'common_only', 'specific')


def load_pinctl(path):
    spec = importlib.util.spec_from_file_location('pinctl_cli', path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


def decode_cl(key):
    """First twelve V3D 4.2 render-list bytes: Tile Rendering Mode Cfg (Common)."""
    raw = b''.join(int(w).to_bytes(4, 'little') for w in key[:3])
    out = {'rcl_bytes': key[3], 'flush_cache': bool(key[4] & 1),
           'bin_independent': bool(key[4] & 2), 'has_bin': bool(key[4] & 0x100)}
    if raw[0] == 121 and raw[1] & 15 == 0:
        out.update(width=int.from_bytes(raw[2:4], 'little'), height=int.from_bytes(raw[4:6], 'little'),
                   render_targets=(raw[1] >> 4)+1, max_bpp=32 << (raw[6] & 3), multisample=bool(raw[6] & 4),
                   double_buffer=bool(raw[6] & 8), early_z_disable=bool(raw[6] & 0x40))
    else:
        out['unparsed'] = raw.hex()
    return out


def decode_csd(key):
    return {'shader': hex(key[0]), 'cfg3': key[1], 'groups': key[2:5]}


CLASS_FIELDS = ('n', 'work', 'queued_us', 'prebin_us', 'bin_us', 'exec_us', 'clean_us')


def class_row(c):
    row = {'id': c[0], 'compute': bool(c[1]), 'key': c[2]}
    row.update(zip(CLASS_FIELDS, c[3:10]))
    row.update(exec_min_us=c[10], exec_max_us=c[11], bos_max=c[12],
               gate_us=dict(zip(GATES, c[13])), gate_jobs=dict(zip(GATES, c[14])))
    return row


def reduce(first, last, traces, frames):
    elapsed = last['now_us']-first['now_us']
    if elapsed <= 0:
        raise SystemExit('Diagnostics clock did not advance')
    per_frame = (lambda us: round(us/frames/1000, 3)) if frames else (lambda us: None)
    old = {c[0]: class_row(c) for c in first['classes']}
    classes = []
    for c in map(class_row, last['classes']):
        base = old.get(c['id'])
        d = {k: c[k]-(base[k] if base else 0) for k in CLASS_FIELDS}
        if d['n'] <= 0:
            continue
        gate_us = {g: c['gate_us'][g]-(base['gate_us'][g] if base else 0) for g in GATES}
        gate_jobs = {g: c['gate_jobs'][g]-(base['gate_jobs'][g] if base else 0) for g in GATES}
        row = {'id': c['id'], 'type': 'csd' if c['compute'] else 'cl',
               'desc': decode_csd(c['key']) if c['compute'] else decode_cl(c['key']),
               'jobs': d['n'], 'jobs_per_frame': round(d['n']/frames, 3) if frames else None,
               'exec_ms_per_frame': per_frame(d['exec_us']), 'bin_ms_per_frame': per_frame(d['bin_us']),
               'overlapped_bin_ms_per_frame': per_frame(d['prebin_us']),
               'clean_ms_per_frame': per_frame(d['clean_us']),
               'exec_us_avg': round(d['exec_us']/d['n'], 1), 'exec_us_min_ever': c['exec_min_us'],
               'exec_us_max_ever': c['exec_max_us'], 'queued_us_avg': round(d['queued_us']/d['n'], 1),
               'work_avg': round(d['work']/d['n'], 1), 'bos_max': c['bos_max'],
               'new_since_first_sample': base is None,
               'gate_wait_us': gate_us, 'gate_jobs': gate_jobs}
        classes.append(row)
    classes.sort(key=lambda r: -(r['exec_us_avg']*r['jobs']))

    def delta(name):
        return last[name]-first[name]
    gates = {}
    for lane in ('csd_behind_cl', 'cl_behind_csd'):
        a, b = first[lane], last[lane]
        us = {g: b[g+'_us']-a[g+'_us'] for g in GATES}
        jobs = {g: b['jobs'][g]-a['jobs'][g] for g in GATES+('never_gated',)}
        gates[lane] = {'idle_lane_wait_us': us, 'idle_lane_wait_ms_per_frame': {g: per_frame(v) for g, v in us.items()},
                       'jobs_by_worst_gate': jobs}
    drain = {k: last['drain'][k]-first['drain'][k] for k in last['drain']}
    result = {
        'scope': 'Software-observed job intervals between OS polls/IRQs, including completion-observation latency. '
                 'Not GPU timestamps. BO sharing is Linux\'s implicit-dependency rule, not proof of a data dependency.',
        'elapsed_us': elapsed, 'frames': frames,
        'frame_ms': round(elapsed/frames/1000, 3) if frames else None,
        'jobs': {'cl': last['retired'][0]-first['retired'][0],
                 'csd': last['retired'][1]-first['retired'][1]},
        'gpu_busy_us': delta('busy_us'), 'gpu_idle_queue_empty_us': delta('idle_empty_us'),
        'gpu_idle_with_queued_work_us': delta('idle_queued_us'),
        'gpu_busy_percent': round(delta('busy_us')/elapsed*100, 3),
        'gpu_idle_queue_empty_ms_per_frame': per_frame(delta('idle_empty_us')),
        'bos_common_to_every_job': last['common_bos'],
        'serial_gate': gates,
        'specific_shared_bo_histogram': dict(zip(('1', '2', '3-4', '5-8', '9+'), (
            b-a for a, b in zip(first['specific_shared_hist'], last['specific_shared_hist'])))),
        'cpu_drains': {**drain, 'ms_per_frame': {k: per_frame(v) for k, v in drain.items() if k.endswith('_us')}},
        'classes': classes,
        'recent_jobs_fields': ['ticket', 'class', 'compute', 'start_us', 'queued_us', 'overlapped_bin_us', 'bin_us',
                               'exec_us', 'clean_us', 'gate_disjoint_us', 'gate_common_only_us',
                               'gate_specific_us', 'work', 'bos', 'shared_min'],
        'recent_jobs': traces,
    }
    return result


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--pinctl', type=Path, default=ROOT.parent/'sdk/tools/pinctl/pinctl.py')
    ap.add_argument('--host', default='192.168.0.10')
    ap.add_argument('--samples', type=int, default=8)
    ap.add_argument('--interval', type=float, default=3)
    ap.add_argument('--front', help='Require this foreground program in every sample')
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    if a.samples < 2 or not 0 < a.interval <= 60:
        ap.error('Use at least two samples and an interval in (0, 60] seconds')
    os.environ.setdefault('PINCTL_OWNER', 'Codex-Vulkan')
    cli = load_pinctl(a.pinctl)
    c = cli.console(argparse.Namespace(host=a.host, token=None, timeout=30, rate=None))
    summaries, traces, perf = [], {}, []
    for i in range(a.samples):
        p = c.json('GET', '/v1/perf')
        if a.front and p.get('bg', {}).get('front', {}).get('id') != a.front:
            raise SystemExit('Foreground changed or cannot be verified; sample rejected')
        s = c.json('GET', '/v1/gpu/jobs?part=0')
        t = c.json('GET', '/v1/gpu/jobs?part=1')
        if not s.get('ok') or not t.get('ok') or s['now_us'] != t['now_us']:
            raise SystemExit('Kernel has no consistent GPU job diagnostics')
        for row in t['trace']:
            traces[row[0]] = row
        summaries.append(s)
        perf.append({k: p.get(k) for k in ('fps', 'throttled', 'arm_mhz', 'temp_c')} |
                    {'gpu_frames': p.get('bg', {}).get('front', {}).get('frames'),
                     'clock_hz': p.get('gpu', {}).get('clock_hz')})
        print('sample', i+1, 'fps', p.get('fps'), 'retired', s['retired'], flush=True)
        if i+1 < a.samples:
            time.sleep(a.interval)
    f0, f1 = perf[0]['gpu_frames'], perf[-1]['gpu_frames']
    frames = f1-f0 if isinstance(f0, int) and isinstance(f1, int) and f1 > f0 else None
    result = reduce(summaries[0], summaries[-1], [traces[k] for k in sorted(traces)], frames)
    result['frames_source'] = 'OS foreground frame counter between the first and last sample'
    result['perf_samples'] = perf
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(result, indent=1)+'\n', encoding='utf-8')
    print('frames', frames, 'frame ms', result['frame_ms'], 'GPU busy %', result['gpu_busy_percent'])
    for lane, g in result['serial_gate'].items():
        print(lane, 'idle-lane wait ms/frame', g['idle_lane_wait_ms_per_frame'], 'jobs', g['jobs_by_worst_gate'])
    for row in result['classes'][:16]:
        print(row['type'], row['jobs_per_frame'], 'jobs/frame', row['exec_ms_per_frame'], 'ms/frame exec',
              row['exec_us_avg'], 'us avg', row['desc'])


if __name__ == '__main__':
    main()
