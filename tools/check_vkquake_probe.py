"""Execute the unmodified vkQuake water shader with host Vulkan validation."""
from pathlib import Path
import subprocess,sys,json,re
ROOT=Path(__file__).resolve().parents[1];p=ROOT/'games/vkquake-platform';out=ROOT/'build/vkquake'
subprocess.run([sys.executable,str(ROOT/'tools/build_vkquake_probe.py'),'--prepare-only'],check=True)
exe=out/('host.exe' if sys.platform=='win32' else 'host')
cmd=['clang','-std=c11','-O2','-Wall','-Wextra','-Wno-missing-braces','-Wno-misleading-indentation','-I'+str(ROOT/'pinstant-sdk/include'),'-I'+str(p/'src'),str(ROOT/'graphics/host/vkquake_test.c'),str(p/'src/probe.c'),str(p/'src/vq_vk.c'),'-o',str(exe)]
if sys.platform!='win32':cmd+=['-ldl','-lm']
subprocess.run(cmd,check=True);r=subprocess.run([str(exe)],cwd=ROOT,text=True,capture_output=True,timeout=90);(out/'host.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr);r.check_returncode()
assert 'VQ RESULT PASS warps=3 wsi=0 verified=1 errors=0' in r.stdout
from PIL import Image
Image.open(out/'water.ppm').save(ROOT/'reports/vkquake-water-host.png')
(ROOT/'reports/vkquake-host.json').write_text(json.dumps({'scope':__doc__,'result':'PASS','source':json.loads((p/'SOURCE.json').read_text()),'warps':re.findall(r'VQ warp time=(\d+) exact=(\d+)/(\d+)',r.stdout),'validation_errors':0,'pixel_check':'at least 97% exact; remaining pixels must match an adjacent texel to allow sin precision at nearest-sampling boundaries','native_WSI':'not tested by this headless host run'},indent=2)+'\n')
