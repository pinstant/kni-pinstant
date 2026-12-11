"""Collect pinctl performance samples and software-observed GPU phase deltas."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

ROOT = Path(__file__).resolve().parents[1]


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--pinctl', type=Path, default=ROOT.parent/'sdk/tools/pinctl/pinctl.py')
    ap.add_argument('--host', default='192.168.0.10:7800')
    ap.add_argument('--samples', type=int, default=6)
    ap.add_argument('--interval', type=float, default=3)
    ap.add_argument('--front', help='Require this foreground program in every sample')
    ap.add_argument('--out', type=Path, required=True)
    a = ap.parse_args()
    if a.samples < 2 or not 0 < a.interval <= 60:
        ap.error('Use at least two samples and an interval in (0, 60] seconds')
    os.environ.setdefault('PINCTL_OWNER', 'Codex-Vulkan')
    samples = []
    for i in range(a.samples):
        r = subprocess.run(
            [sys.executable, str(a.pinctl), '--host', a.host, 'perf', '--json'],
            text=True, capture_output=True)
        if r.returncode:
            raise SystemExit(r.stderr.strip() or f'pinctl exited {r.returncode}')
        p = json.loads(r.stdout)
        if not p.get('ok') or not p.get('gpu', {}).get('up'):
            raise SystemExit('Kernel has no available GPU diagnostics')
        if a.front and p.get('bg', {}).get('front', {}).get('id') != a.front:
            raise SystemExit('Foreground changed or cannot be verified; sample rejected')
        if p['fps'] <= 0:
            raise SystemExit('No displayed frames; wait for gameplay before sampling')
        samples.append(p)
        print('sample', i+1, 'fps', p['fps'], 'GPU MHz', p['gpu']['clock_hz']/1000000,
              'phase', p['gpu']['phase'], flush=True)
        if i+1 < a.samples:
            time.sleep(a.interval)

    first, last = samples[0]['gpu'], samples[-1]['gpu']
    elapsed = last['sample_us']-first['sample_us']
    delta = {k: last['observed_us'][k]-v for k, v in first['observed_us'].items()}
    if elapsed <= 0 or any(v < 0 for v in delta.values()) or abs(sum(delta.values())-elapsed) > 1:
        raise SystemExit('Phase counters reset or do not cover the sampled interval')
    result = {
        'scope': 'Read-only software-observed phase intervals, including completion-observation latency; not hardware timestamps.',
        'elapsed_us': elapsed,
        'phase_us': delta,
        'phase_percent': {k: round(v/elapsed*100, 3) for k, v in delta.items()},
        'clock_hz_range': [min(s['gpu']['clock_hz'] for s in samples),
                           max(s['gpu']['clock_hz'] for s in samples)],
        'axi_max_len_values': sorted({s['gpu']['axi_max_len'] for s in samples}),
        'throttled_values': sorted({s['throttled'] for s in samples}),
        'current_power_flags_values': sorted({s['throttled'] & 0xf for s in samples}),
        'historical_power_flags_values': sorted({(s['throttled'] >> 16) & 0xf for s in samples}),
        'performance_usable': not any(s['throttled'] & 0xf for s in samples),
        'err_stat_raw_values': sorted({s['gpu']['err_stat'] for s in samples}),
        'mmu_fault_values': sorted({s['gpu']['mmu_faults'] for s in samples}),
        'completed_jobs': {k: last[k]-first[k] for k in ('cl_jobs', 'csd_jobs')},
        'samples': samples,
    }
    if 'bin_render_overlap_us' in first and 'bin_render_overlap_us' in last:
        result['bin_render_overlap_us'] = last['bin_render_overlap_us']-first['bin_render_overlap_us']
        result['bin_prefetches'] = last['bin_prefetches']-first['bin_prefetches']
        result['bin_render_overlap_percent'] = round(result['bin_render_overlap_us']/elapsed*100, 3)
    a.out.parent.mkdir(parents=True, exist_ok=True)
    a.out.write_text(json.dumps(result, indent=2)+'\n', encoding='utf-8')
    print('Observed phase percentages:', result['phase_percent'])
    if not result['performance_usable']:
        print('WARNING: active power/thermal limiting observed; this is a diagnostic sample, not an unrestricted performance baseline.')


if __name__ == '__main__':
    main()
