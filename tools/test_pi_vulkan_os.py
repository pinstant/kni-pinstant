"""Test integrated firmware with the real screensaver lifecycle, preserving rollback.

Stages only our Pipes preview. Saves a fresh firmware/config baseline, runs two
idle/wake cycles, restores the user's screensaver setting, and verifies slots.
Failed tests restore normal firmware. --keep-on-success retains a tested upgrade
and the saved normal firmware as its fallback.
"""
from pathlib import Path
import subprocess,sys,os,time,json,hashlib,datetime,argparse,re
ROOT=Path(__file__).resolve().parents[1]
p=argparse.ArgumentParser();p.add_argument('--kernel',required=True);p.add_argument('--keep-on-success',action='store_true')
p.add_argument('--owner',default='Codex-Vulkan');p.add_argument('--wait-lock',type=int,default=0,help='Minutes to wait for an existing device test')
p.add_argument('--require-independent-progress',action='store_true',help='Require PTH4 worker/GPU progress with the main thread busy')
a=p.parse_args();os.chdir(ROOT)
os.environ['PINCTL_OWNER']=a.owner;os.environ['PINCTL_ALLOW_ACTIVE_USE']='1'
cli=[sys.executable,str(ROOT/'pinstant-sdk/tools/pinctl/pinctl.py'),'--host','192.168.0.10']
def run(*args):
    r=subprocess.run(cli+list(args),text=True,capture_output=True)
    if r.returncode:raise RuntimeError(r.stderr or r.stdout)
    return r.stdout
def retry(*args):
    for n in range(30):
        try:return run(*args)
        except RuntimeError:
            if n==29:raise
            time.sleep(2)
def sha(path):return hashlib.sha256(Path(path).read_bytes()).hexdigest()
def progress(value,label):subprocess.run(['node',r'~\.claude\progress.js','set','vulkan-os-pi',str(value),label],check=True)
def dashboard(status):
    s=status['program'];return s['front'].get('id')=='org.pinstant.dashboard' or any(
        b['id']=='org.pinstant.dashboard' and b['state']=='running' for b in s['behind'])
progress(0,'Wait Pi test slot')
try:print(run('lock','--owner',a.owner,'--wait',str(a.wait_lock)),flush=True)
except RuntimeError:
    subprocess.run(['node',r'~\.claude\progress.js','done','vulkan-os-pi'],check=True)
    raise
stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
out=ROOT/'build/hardware'/('vulkan-os-'+stamp);out.mkdir(parents=True)
baseline=out/'normal-kernel8.img';metadata=out/'normal-os.json';config=out/'screensaver-original.json'
stage=ROOT/'pinstant-sdk/apps/screensavers/pipes-vulkan/build/pkg'
id='org.pinstant.saver.pipes-vulkan';kernel=Path(a.kernel)
record={'started':stamp,'directory':str(out.relative_to(ROOT)),'kernel_sha256':sha(kernel),'cycles':[],
        'requires_independent_gpu_progress':a.require_independent_progress}
deployed=False;configured=False;config_existed=False;passed=False;failure=None
try:
    progress(5,'Save current firmware')
    print(retry('get','sys:/os/current/kernel8.img',str(baseline)),flush=True)
    print(retry('get','sys:/os/current/os.json',str(metadata)),flush=True)
    normal=sha(baseline);assert json.loads(metadata.read_text())['sha256']==normal
    record['normal_sha256']=normal
    try:print(run('get','sys:/system/config/screensaver.json',str(config)),flush=True);config_existed=True
    except RuntimeError as e:
        if '404' not in str(e):raise
    m=json.loads((stage/'manifest.json').read_text());assert m['id']==id
    record['elf_sha256']=sha(stage/'game.elf');record['manifest_sha256']=sha(stage/'manifest.json')
    root='card:/pinstant/games/'+id
    for folder in ['', '/licenses','/media']:print(run('mkdir',root+folder),flush=True)
    for file in sorted(stage.rglob('*')):
        if file.is_file():print(run('put',str(file),root+'/'+file.relative_to(stage).as_posix()),flush=True)
    settings=out/'screensaver-test.json';settings.write_text(json.dumps({'timeout_min':1,'choice':id})+'\n')
    configured=True;print(run('put',str(settings),'sys:/system/config/screensaver.json'),flush=True)
    (out/'before.log').write_text(run('logs','--all'))
    progress(15,'Boot integrated OS')
    deployed=True;print(run('deploy-os',str(kernel),'--wait'),flush=True)
    for cycle in range(2):
        progress(25+cycle*25,'Test Pipes idle wake')
        end=time.monotonic()+240
        while True:
            log=retry('logs','--all');(out/f'cycle-{cycle+1}.log').write_text(log)
            if any(message in log for message in ['!Pipes Vulkan','!Vulkan needs OS foreground','!Vulkan platform initialization failed','!This app uses Vulkan (preview)','!Vulkan (preview)']):
                raise RuntimeError('Pipes reported a fatal initialization/rendering error; see cycle log')
            # Each restarted instance logs frame 120; compare the count with
            # completed cycles so a prior run cannot satisfy this one.
            if log.count('PIPES_VK frame 120 ')>cycle:break
            assert time.monotonic()<end,'Pipes did not render 120 frames in its screensaver slot'
            time.sleep(2)
        status=json.loads(run('status'));assert status['program']['front']['id']==id
        independent=log.count('PIPES_VK independent GPU progress PASS')>cycle
        if a.require_independent_progress:assert independent,'GPU work did not progress independently of the main pump'
        image=out/f'pipes-cycle-{cycle+1}.png'
        print(run('shot',str(image),'--scale','2'),flush=True)
        print(run('key','esc'),flush=True)
        end=time.monotonic()+30
        while True:
            status=json.loads(retry('status'))
            if dashboard(status) and status['program']['front'].get('id')!=id:break
            assert time.monotonic()<end,'Dashboard did not return after wake'
            time.sleep(1)
        log=run('logs','--all');(out/f'cycle-{cycle+1}-wake.log').write_text(log)
        teardown=[line for line in log.splitlines() if 'abi: '+id+' torn down' in line]
        assert len(teardown)>cycle,'Screensaver teardown not recorded'
        pools=re.findall(r'abi: slot 2 pool (\d+)K used after teardown',log)
        assert len(pools)>cycle,'GPU pool accounting missing'
        record['cycles'].append({'image':str(image.relative_to(ROOT)),'gpu_pool_after_kib':int(pools[-1]),'dashboard_resumed':True,'independent_gpu_progress':independent})
    assert record['cycles'][0]['gpu_pool_after_kib']==record['cycles'][1]['gpu_pool_after_kib'],'GPU pool grew across restarts'
    passed=True;record['hardware_passed']=True
    print('Two real screensaver render/wake/teardown cycles PASS',flush=True)
except Exception as e:
    failure=e;record['hardware_passed']=False;record['error']=str(e)
    try:(out/'failure.log').write_text(run('logs','--all'))
    except RuntimeError:pass
finally:
    if configured:
        if config_existed:print(retry('put',str(config),'sys:/system/config/screensaver.json'),flush=True)
        else:print(retry('rm','sys:/system/config/screensaver.json'),flush=True)
        record['screensaver_setting_restored']=True
    keep=passed and a.keep_on_success
    if deployed and not keep:
        progress(75,'Restore saved firmware')
        for n in range(3):
            try:print(run('deploy-os',str(baseline),'--wait'),flush=True);break
            except RuntimeError:
                if n==2:raise
                time.sleep(3)
    if deployed:
        end=time.monotonic()+240
        while 'tryboot: promoted os/next' not in retry('logs','--all'):
            assert time.monotonic()<end,'Firmware promotion did not finish'
            time.sleep(2)
        progress(85,'Verify firmware rollback')
        expected=record['kernel_sha256'] if keep else record['normal_sha256']
        prev=out/'previous-os.json';print(retry('get','sys:/os/previous/os.json',str(prev)),flush=True)
        previous=json.loads(prev.read_text())['sha256']
        if not keep and previous==record['kernel_sha256']:
            print(run('put',str(baseline),'sys:/os/previous/kernel8.img'),flush=True)
            print(run('put',str(metadata),'sys:/os/previous/os.json'),flush=True)
            previous=record['normal_sha256']
        assert previous==record['normal_sha256'],'Fallback is not the saved normal firmware'
        for slot,value in [('current',expected),('previous',previous)]:
            dest=out/f'verified-{slot}.img';print(retry('get',f'sys:/os/{slot}/kernel8.img',str(dest)),flush=True)
            assert sha(dest)==value
        if not keep:print(run('put',str(metadata),'sys:/os/current/os.json'),flush=True)
        s=json.loads(run('status'));assert dashboard(s)
        record['firmware']={'upgrade_retained':keep,'current_verified':True,'fallback_verified':True,'dashboard_running':True}
    print(run('unlock','--owner',a.owner),flush=True);record['lock_released']=True
    (ROOT/'build/hardware/vulkan-os-result.json').write_text(json.dumps(record,indent=2)+'\n')
    subprocess.run(['node',r'~\.claude\progress.js','done','vulkan-os-pi'],check=True)
if failure:raise failure
