"""Link the vkQuake renderer to actual native Mesa with the checked fake-GPU OS fixture."""
from pathlib import Path,PurePosixPath
import subprocess,sys,json,shlex,re
ROOT=Path(__file__).resolve().parents[1];prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def path(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
driver=json.loads((ROOT/'build/mesa-x86_64-native-result.json').read_text())['driver'];build=str(PurePosixPath(driver).parents[3]);ninja=str(PurePosixPath(driver).parents[5]/'env/bin/ninja')
link=subprocess.check_output(prefix+[ninja,'-C',build,'-t','commands','src/broadcom/vulkan/libvulkan_broadcom.so'],text=True).splitlines()[-1];inputs=[];whole=False
for token in shlex.split(link):
    if '--whole-archive' in token:whole=True;continue
    if '--no-whole-archive' in token:whole=False;continue
    if token.endswith(('.o','.a','.so')) and token!=driver and not token.endswith('libvulkan_broadcom.so'):
        name=str(PurePosixPath(build)/token) if not token.startswith('/') else token
        inputs+=['-Wl,--whole-archive',name,'-Wl,--no-whole-archive'] if whole else [name]
objects=[];exe='/tmp/pinstant-vkquake-native'
for i,source in enumerate(['graphics/mesa-native/test_vkquake_driver.c','games/vkquake-platform/src/probe.c','games/vkquake-platform/src/vq_vk.c']):
    obj=exe+str(i)+'.o';objects.append(obj)
    subprocess.run(prefix+['cc','-std=c11','-O1','-g','-Wall','-Wextra','-Wno-missing-braces','-Wno-misleading-indentation','-I'+path(ROOT/'pinstant-sdk/include'),'-I'+path(ROOT/'games/vkquake-platform/src'),'-I'+path(ROOT.parent/'console-native-threads/src/kernel'),'-c',path(ROOT/source),'-o',obj],check=True)
subprocess.run(prefix+['c++',*objects,'-o',exe,'-Wl,--start-group',*inputs,'-Wl,--end-group','-ldl','-pthread','-lm','-lz','-ldrm'],check=True)
r=subprocess.run(prefix+['timeout','90',exe],text=True,capture_output=True);(ROOT/'build/vkquake/native-contract.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr);r.check_returncode()

m=re.search(r'vkQuake native contract PASS CSD=(\d+) CL=(\d+) BOs=(\d+) all freed',r.stdout)
assert m and int(m[1])==3 and int(m[2])>0
(ROOT/'reports/vkquake-native-contract.json').write_text(json.dumps({'CSD_jobs':int(m[1]),'CL_jobs':int(m[2]),'BOs_freed':int(m[3]),'scope':'actual native Mesa, fake GPU completion; not pixel proof','features':['upstream water compute pipeline','sampled texture','storage image','depth-stencil clear','transfer-src swapchain','cleanup']},indent=2)+'\n')
