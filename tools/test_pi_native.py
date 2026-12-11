"""Authorized test-and-restore slot for the private native boot diagnostic.

Requires an already-owned console lock. Always attempts normal firmware restore
after deploying a candidate, and verifies both firmware slots before unlocking.
"""
from pathlib import Path
import argparse, subprocess, os, json, hashlib, time, datetime, re
ROOT=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser()
parser.add_argument('--kernel',required=True)
parser.add_argument('--package',required=True)
parser.add_argument('--name',required=True)
parser.add_argument('--require',action='append',default=[])
parser.add_argument('--owner',default='Codex-Vulkan')
parser.add_argument('--stage-dir',help='Directly update only the private diagnostic folder; bypass shared inbox installer')
parser.add_argument('--launch-stage-dir',help='After the known-good boot probe, stage and launch this diagnostic')
parser.add_argument('--test-timeout',type=int,default=120,help='Maximum marker wait within the authorized test slot')
parser.add_argument('--capture-present',help='Capture the actual Pi display after the triangle presentation marker')
args=parser.parse_args()
os.chdir(ROOT)
os.environ['PINCTL_OWNER']=args.owner
os.environ['PINCTL_ALLOW_ACTIVE_USE']='1' # persistent user authorization: test and restore
cli=[os.sys.executable,str(ROOT/'pinstant-sdk/tools/pinctl/pinctl.py'),'--host','192.168.0.10']
def run(*command):
    r=subprocess.run(cli+list(command),text=True,stdout=subprocess.PIPE,stderr=subprocess.PIPE)
    if r.returncode: raise RuntimeError(r.stderr or r.stdout)
    return r.stdout
def retry(*command):
    for attempt in range(45):
        try:return run(*command)
        except RuntimeError:
            if attempt==44:raise
            time.sleep(2)
def sha(p):return hashlib.sha256(Path(p).read_bytes()).hexdigest()
def stage_private(directory):
    stage=Path(directory)
    manifest=json.loads((stage/'manifest.json').read_text())
    assert manifest['id']=='org.pinstant.native-thread-probe' and manifest['entry']=='game.elf'
    for local in sorted(stage.rglob('*')):
        if local.is_file():
            relative=local.relative_to(stage).as_posix()
            print(run('put',str(local),'card:/pinstant/games/org.pinstant.native-thread-probe/'+relative),flush=True)
assert run('lock','--status').startswith('held by '+args.owner+' '),'Console lock is not ours'
stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
out=ROOT/'build/hardware'/f'{args.name}-{stamp}';out.mkdir(parents=True)
baseline=out/'normal-kernel8.img';metadata=out/'normal-os.json'
print('Saving fresh normal baseline',flush=True)
print(retry('get','sys:/os/current/kernel8.img',str(baseline)),flush=True)
print(retry('get','sys:/os/current/os.json',str(metadata)),flush=True)
normal_sha=sha(baseline);test_sha=sha(args.kernel)
assert json.loads(metadata.read_text())['sha256']==normal_sha,'Incoherent baseline'
record={'name':args.name,'started':stamp,'directory':str(out.relative_to(ROOT)),
        'normal_sha256':normal_sha,'kernel_sha256':test_sha,'package_sha256':sha(args.package)}
record['staged_diagnostics']={}
for kind,directory in [('boot',args.stage_dir),('live_launch',args.launch_stage_dir)]:
    if directory:
        stage=Path(directory)
        record['staged_diagnostics'][kind]={
            'version':json.loads((stage/'manifest.json').read_text())['version'],
            'manifest_sha256':sha(stage/'manifest.json'),'elf_sha256':sha(stage/'game.elf')}
failure=None
deployed=False
try:
    if args.stage_dir:
        stage_private(args.stage_dir)
        # Only remove this task's own stale queued package; unrelated inbox
        # entries are untouched. The exact package remains saved locally.
        name=Path(args.package).name
        assert name.startswith('org.pinstant.native-thread-probe-')
        if any(line.split()[-1]==name for line in run('ls','card:/pinstant/inbox').splitlines() if line.split()):
            print(run('rm','card:/pinstant/inbox/'+name),flush=True)
    else:
        print(run('deploy-app',args.package),flush=True)
        version=re.search(r'org\.pinstant\.native-thread-probe-(\d+)\.tar\.zst$',Path(args.package).name)
        assert version,'Only this task\'s private diagnostic package is supported'
        installed='games: installed org.pinstant.native-thread-probe v'+version[1]+' '
        end=time.monotonic()+120
        while installed not in run('logs','--all'):
            assert time.monotonic()<end,'Diagnostic installation did not finish; use direct staging to bypass unrelated inbox jobs'
            time.sleep(1)
    (out/'before.log').write_text(run('logs','--all'))
    deployed=True # even a partly failed deploy must trigger restoration
    print(run('deploy-os',args.kernel,'--wait'),flush=True)
    if args.launch_stage_dir:
        end=time.monotonic()+120
        while 'APPTHREADS boot probe returned 0 (all workers retired)' not in run('logs','--all'):
            assert time.monotonic()<end,'Known-good boot probe did not run'
            time.sleep(1)
        (out/'known-good-boot.log').write_text(run('logs','--all'))
        stage_private(args.launch_stage_dir)
        # Recovery may have opened Wi-Fi setup while networking initialized.
        # Close it before launching: PTH correctly denies an obscured app.
        print(run('key','esc'),flush=True)
        time.sleep(1)
        print(run('launch','org.pinstant.native-thread-probe'),flush=True)
    markers=args.require+['APPTHREADS boot probe returned 0 (all workers retired)']
    end=time.monotonic()+args.test_timeout
    captured=False
    while True:
        log=retry('logs','--all');(out/'test-boot.log').write_text(log)
        if args.capture_present and not captured and 'VK_TRIANGLE present visible' in log:
            assert 'NATIVE VULKAN PASS:' not in log,'Presentation ended before screenshot; replay after a known-good boot'
            print(run('shot',args.capture_present,'--scale','1'),flush=True)
            captured=True
            record['display_capture']=args.capture_present
        if all(marker in log for marker in markers): break
        assert time.monotonic()<end,'Missing hardware markers: '+repr([m for m in markers if m not in log])
        time.sleep(1)
    record['hardware_passed']=True
    print('Hardware markers PASS',flush=True)
except Exception as e:
    failure=e;record['hardware_passed']=False;record['test_error']=str(e)
    try:(out/'previous-boot.log').write_text(run('logs','--previous'))
    except RuntimeError:pass
finally:
    if deployed:
        print('Restoring normal firmware',flush=True)
        for attempt in range(3):
            try:
                print(run('deploy-os',str(baseline),'--wait'),flush=True)
                break
            except RuntimeError as e:
                if attempt==2:raise
                print('Retrying the saved normal firmware after:',e,flush=True)
                time.sleep(3)
        # Promotion starts only after confirmation and can temporarily rename
        # metadata. Let its background write finish before inspecting slots.
        end=time.monotonic()+180
        while True:
            promoted='tryboot: promoted os/next' in run('logs','--all')
            if promoted: break
            assert time.monotonic()<end,'Normal firmware promotion did not finish'
            time.sleep(2)
        cur=out/'current-os.json';prev=out/'previous-os.json'
        print(retry('get','sys:/os/current/os.json',str(cur)),flush=True)
        print(retry('get','sys:/os/previous/os.json',str(prev)),flush=True)
        previous=json.loads(prev.read_text())['sha256']
        if previous==test_sha:
            print(run('put',str(baseline),'sys:/os/previous/kernel8.img'),flush=True)
            print(run('put',str(metadata),'sys:/os/previous/os.json'),flush=True)
            previous=normal_sha
        assert previous!=test_sha,'Experimental fallback remains'
        for slot,expected in [('current',normal_sha),('previous',previous)]:
            target=out/f'verified-{slot}.img'
            print(retry('get',f'sys:/os/{slot}/kernel8.img',str(target)),flush=True)
            assert sha(target)==expected,f'{slot} firmware differs'
        print(run('put',str(metadata),'sys:/os/current/os.json'),flush=True)
        status=run('status');(out/'restored-status.json').write_text(status)
        program=json.loads(status)['program']
        assert program['front']['id']=='org.pinstant.dashboard' or any(
            p['id']=='org.pinstant.dashboard' and p['state']=='running' for p in program['behind'])
        record['restoration']={'current_verified':True,'fallback_sha256':previous,
            'fallback_verified':True,'normal_metadata_restored':True,'dashboard_running':True}
    print(run('unlock','--owner',args.owner),flush=True)
    record['lock_released']=True
    (ROOT/'build/hardware'/f'{args.name}-result.json').write_text(json.dumps(record,indent=2)+'\n')
if failure:raise failure
print('Native hardware slot PASS; normal firmware verified and lock released',flush=True)
