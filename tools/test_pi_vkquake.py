"""Verify the installed vkQuake renderer bring-up under an existing Pi lock."""
from pathlib import Path
import argparse,importlib.util,types,time,http.client,json,hashlib,datetime,re
ROOT=Path(__file__).resolve().parents[1]
ap=argparse.ArgumentParser();ap.add_argument('--pinctl',type=Path,default=ROOT/'pinstant-sdk/tools/pinctl/pinctl.py');ap.add_argument('--cycles',type=int,default=2);ap.add_argument('--recover-log',type=Path);a=ap.parse_args();assert a.cycles>0
if a.recover_log:
 raw=a.recover_log.read_text();segments=raw.split('games: launching org.pinstant.vkquake-platform')[1:]
 assert len(segments)>=a.cycles,'Not enough complete launches in recovered log'
 cycles=[]
 for index,log in enumerate(segments):
  assert 'VQ RESULT PASS warps=3 wsi=1 verified=1 errors=0' in log
  assert 'VQ swapchain transfer-src + depth/stencil PASS' in log
  assert 'games: org.pinstant.vkquake-platform exited (0)' in log
  assert '0 BOs 0 files' in log and 'slot 0 pool 8196K' in log
  assert not any(x in log for x in ['VQ RESULT FAIL','worker fault','asynchronous job failed'])
  warps=re.findall(r'VQ warp time=(\d+) exact=(\d+)/(\d+)',log)
  assert len(warps)==3 and all(int(total)==262144 and int(exact)>=int(total)*.97 for _,exact,total in warps)
  cycles.append({'cycle':index+1,'warps':warps,'swapchain_transfer_src':True,'depth_stencil_clear':True,'clean_teardown':True,'log_sha256':hashlib.sha256(log.encode()).hexdigest()})
 report={'status':'PASS','scope':'vkQuake renderer/platform bring-up; not the complete game','source':json.loads((ROOT/'games/vkquake-platform/SOURCE.json').read_text()),'cycles':cycles,'completion_verified_from':'recovered console log after transport interruption','native_validation_layers':False}
 (ROOT/'reports/vkquake-pi.json').write_text(json.dumps(report,indent=2)+'\n')
 print('vkQuake recovered hardware evidence PASS',len(cycles),'cycles')
 raise SystemExit(0)
spec=importlib.util.spec_from_file_location('pin',a.pinctl);p=importlib.util.module_from_spec(spec);spec.loader.exec_module(p);assert p.lock_read()[0]=='Codex-Vulkan'
c=p.console(types.SimpleNamespace(host='192.168.0.10',token=None,timeout=10,rate=None));original=c.request
def request(*args,**kwargs):
 end=time.monotonic()+180
 while True:
  try:return original(*args,**kwargs)
  except (OSError,http.client.HTTPException) as e:
   if time.monotonic()>=end:raise
   print('Transport retry',type(e).__name__,flush=True);time.sleep(5)
c.request=request
stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ');out=ROOT/'build/vkquake'/stamp;out.mkdir(parents=True)
def dashboard(status):
 if status['program']['front']['id']=='org.pinstant.dashboard':return True
 if status['program']['front']['kind']=='saver' and any(x['id']=='org.pinstant.dashboard' for x in status['program']['behind']):
  c.json('POST','/v1/input/key',{'key':'ESC','action':'tap','hold_ms':50})
  return c.json('GET','/v1/status')['program']['front']['id']=='org.pinstant.dashboard'
 return False
initial=c.json('GET','/v1/status');assert dashboard(initial)
report={'status':'RUNNING','scope':'vkQuake renderer/platform bring-up; not the complete game','cycles':[],'source':json.loads((ROOT/'games/vkquake-platform/SOURCE.json').read_text())}
try:
 for cycle in range(a.cycles):
  r,_=c.request('GET','/v1/logs?since=0');cursor=r.getheader('X-Log-Next');log='';shot=False;start=time.monotonic()
  c.json('POST','/v1/debug/navigate',{'target':'app','id':'org.pinstant.vkquake-platform'})
  end=time.monotonic()+210
  while True:
   r,data=c.request('GET','/v1/logs?since='+cursor);cursor=r.getheader('X-Log-Next') or cursor;text=data.decode(errors='replace');log+=text;(out/f'cycle-{cycle+1}.log').write_text(log)
   for line in text.splitlines():
    if any(s in line for s in ['VQ ','worker fault','pool 8196']):print(line,flush=True)
   assert not any(s in log for s in ['VQ RESULT FAIL','VQ warp mismatch','VQ swapchain readback mismatch','worker fault','asynchronous job failed']),log
   if not shot and 'VQ upstream water visible' in log:
    _,raw=c.request('GET','/v1/screenshot?scale=2',timeout=30);parts=raw.split(b'\n',3);w,h=map(int,parts[1].split());p.png_write(str(out/'water-pi.png'),w,h,parts[3][:w*h*3]);shot=True
   status=c.json('GET','/v1/status');assert status['uptime_ms']>=initial['uptime_ms'],'Unexpected reboot'
   if ('VQ RESULT PASS warps=3 wsi=1 verified=1 errors=0' in log and 'VQ swapchain transfer-src + depth/stencil PASS' in log
       and '0 BOs 0 files' in log and 'slot 0 pool 8196K' in log and dashboard(status)):break
   assert time.monotonic()<end,'vkQuake renderer did not finish cleanly';time.sleep(.5)
  report['cycles'].append({'cycle':cycle+1,'elapsed_s':round(time.monotonic()-start,2),'warps':re.findall(r'VQ warp time=(\d+) exact=(\d+)/(\d+)',log),'swapchain_transfer_src':True,'depth_stencil_clear':True,'clean_teardown':True,'log_sha256':hashlib.sha256(log.encode()).hexdigest()})
  if shot:(ROOT/'reports/vkquake-water-pi.png').write_bytes((out/'water-pi.png').read_bytes())
 report['status']='PASS';report['uptime_continuous']=True;report['native_validation_layers']=False
 print('vkQuake Pi renderer PASS',a.cycles,'cycles',flush=True)
except BaseException as e:report['status']='FAIL';report['error']=str(e);raise
finally:(ROOT/'reports/vkquake-pi.json').write_text(json.dumps(report,indent=2)+'\n')
