"""Run the actual Pipes Vulkan renderer on the host with Khronos validation."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1];sdk=ROOT/'pinstant-sdk'
out=ROOT/'build/pipes-vulkan';out.mkdir(parents=True,exist_ok=True)
exe=out/('host.exe' if sys.platform=='win32' else 'host')
cmd=['clang','-std=c11','-O2','-Wall','-Wextra','-Werror','-D_CRT_SECURE_NO_WARNINGS','-DPIN_PIPES_HOST_TEST','-DPIN_PIPES_VULKAN','-DSS_NO_GL',
     '-I'+str(sdk/'include'),'-I'+str(sdk/'apps/screensavers/pipes-vulkan/src'),'-I'+str(sdk/'apps/screensavers/common'),
     str(ROOT/'graphics/host/pipes_test.c'),str(sdk/'apps/screensavers/pipes/src/main.c'),
     str(sdk/'apps/screensavers/pipes-vulkan/src/pipes_vk.c'),str(sdk/'apps/screensavers/common/ss.c'),'-o',str(exe)]
if sys.platform!='win32':cmd+=['-ldl','-lm']
subprocess.run(cmd,check=True)
r=subprocess.run([str(exe)],cwd=ROOT,text=True,capture_output=True,timeout=90)
(out/'host.log').write_text(r.stdout+'\n'+r.stderr)
print(r.stdout);print(r.stderr);r.check_returncode()
from PIL import Image
Image.open(out/'host-frame.ppm').save(out/'host-frame.png')
(ROOT/'reports/pipes-vulkan-host.json').write_text(json.dumps({'scope':'Host Vulkan rendering with optimal targets; OS adapter is a host fixture, native linear scanout requires Pi proof',
    'result':r.stdout.strip().splitlines()[-1],'log':'build/pipes-vulkan/host.log','image':'build/pipes-vulkan/host-frame.png'},indent=2)+'\n')
