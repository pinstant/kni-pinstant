"""Run real host Vulkan compute, exact data/guard checks and validation."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1];p=ROOT/'games/vulkan-compute-probe';out=ROOT/'build/compute'
subprocess.run([sys.executable,str(ROOT/'tools/build_compute_probe.py'),'--prepare-only'],check=True)
exe=out/('host.exe' if sys.platform=='win32' else 'host');cmd=['clang','-std=c11','-O2','-Wall','-Wextra','-Wno-misleading-indentation','-I'+str(ROOT/'pinstant-sdk/include'),'-I'+str(p/'src'),str(ROOT/'graphics/host/compute_test.c'),str(p/'src/probe.c'),str(p/'src/compute_vk.c'),'-o',str(exe)]
if sys.platform!='win32':cmd+=['-ldl']
subprocess.run(cmd,check=True);r=subprocess.run([str(exe)],cwd=ROOT,text=True,capture_output=True,timeout=90);(out/'host.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr);r.check_returncode();assert 'PASS cases=17 dispatches=32 verified=1 errors=0' in r.stdout
(ROOT/'reports/compute-host.json').write_text(json.dumps({'scope':__doc__,'result':'PASS','cases':17,'counts':[1,63,64,65,257,4097,65537],'dispatches':32,'checks':['GPU-written indirect arguments','3-D group count uniforms','changed-argument replay','zero count in each dimension','per-dispatch shared storage','exact SSBO transform','shared-memory reduction/barriers','buffer atomics','guard words','transfer-to-compute','compute-to-compute via semaphore','compute-to-host visibility'],'validation_errors':0},indent=2)+'\n')
