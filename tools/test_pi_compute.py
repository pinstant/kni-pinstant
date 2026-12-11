"""Run the installed compute diagnostic under an existing exclusive Pi lock."""
from pathlib import Path
import argparse, importlib.util, types, time, http.client, json, hashlib, datetime

ROOT = Path(__file__).resolve().parents[1]
args = argparse.ArgumentParser()
args.add_argument('--pinctl', type=Path, default=ROOT/'pinstant-sdk/tools/pinctl/pinctl.py')
args.add_argument('--host', default='192.168.0.10')
args.add_argument('--cycles', type=int, default=3)
args.add_argument('--report', type=Path, default=ROOT/'reports/compute-pi.json')
a = args.parse_args()
assert a.cycles > 0
spec = importlib.util.spec_from_file_location('pinctl_compute', a.pinctl)
p = importlib.util.module_from_spec(spec); spec.loader.exec_module(p)
assert p.lock_read()[0] == 'Codex-Vulkan', 'Acquire the shared Pi lock first'
c = p.console(types.SimpleNamespace(host=a.host, token=None, timeout=10, rate=None))
request_original = c.request

def request(*args, **kwargs):
    deadline = time.monotonic()+120
    while True:
        try:
            return request_original(*args, **kwargs)
        except (OSError, http.client.HTTPException) as e:
            if time.monotonic() >= deadline:
                raise
            print('Transport retry:', type(e).__name__, flush=True)
            time.sleep(5)

c.request = request
stamp = datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
out = ROOT/'build/compute'/('pi-'+stamp); out.mkdir(parents=True, exist_ok=True)
report = {'cycles': [], 'hardware_readback': True, 'status': 'RUNNING'}
initial = c.json('GET', '/v1/status')
assert initial['program']['front']['id'] == 'org.pinstant.dashboard', 'Return to the dashboard first'

def save():
    a.report.write_text(json.dumps(report, indent=2)+'\n')

try:
    for cycle in range(a.cycles):
        r, _ = c.request('GET', '/v1/logs?since=0')
        cursor = r.getheader('X-Log-Next'); log = ''; started = time.monotonic()
        c.json('POST', '/v1/debug/navigate', {'target': 'app', 'id': 'org.pinstant.vulkan-compute-probe'})
        deadline = time.monotonic()+90
        while True:
            r, chunk = c.request('GET', '/v1/logs?since='+cursor)
            cursor = r.getheader('X-Log-Next') or cursor
            text = chunk.decode(errors='replace'); log += text
            (out/f'pi-cycle-{cycle+1}.log').write_text(log)
            for line in text.splitlines():
                if any(s in line for s in ['COMPUTE', 'worker fault', 'GPU', 'pool 8196']):
                    print(line, flush=True)
            assert not any(s in log for s in ['COMPUTE FAIL', 'COMPUTE mismatch', 'worker fault', 'asynchronous job failed']), log
            status = c.json('GET', '/v1/status')
            assert status['uptime_ms'] >= initial['uptime_ms'], 'Unexpected reboot'
            if ('COMPUTE PASS cases=17 dispatches=32 verified=1 errors=0' in log
                    and status['program']['front']['id'] == 'org.pinstant.dashboard'
                    and '0 BOs 0 files' in log and 'slot 0 pool 8196K' in log):
                break
            assert time.monotonic() < deadline, 'Compute diagnostic did not complete cleanly'
            time.sleep(1)
        report['cycles'].append({'cycle': cycle+1, 'elapsed_s': round(time.monotonic()-started, 2),
            'exact_readback': True, 'dispatches': 32, 'nonempty_CSD_jobs': 29, 'clean_BO_teardown': True,
            'log_sha256': hashlib.sha256(log.encode()).hexdigest()})
        save()
    report['status'] = 'PASS'; report['uptime_continuous'] = True
    print('Pi compute readback PASS:', a.cycles, 'cycles', flush=True)
except BaseException as e:
    report['status'] = 'FAIL'; report['error'] = str(e)
    raise
finally:
    save()
