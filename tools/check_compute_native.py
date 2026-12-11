"""Link the compute probe to actual native Mesa with the checked fake-GPU OS fixture."""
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
objects=[];exe='/tmp/pinstant-compute-native'
for i,source in enumerate(['graphics/mesa-native/test_compute_driver.c','games/vulkan-compute-probe/src/probe.c','games/vulkan-compute-probe/src/compute_vk.c']):
    obj=exe+str(i)+'.o';objects.append(obj)
    subprocess.run(prefix+['cc','-std=c11','-O1','-g','-Wall','-Wextra','-Wno-missing-braces','-Wno-misleading-indentation','-I'+path(ROOT/'pinstant-sdk/include'),'-I'+path(ROOT/'games/vulkan-compute-probe/src'),'-I'+path(ROOT.parent/'console-native-threads/src/kernel'),'-c',path(ROOT/source),'-o',obj],check=True)
subprocess.run(prefix+['c++',*objects,'-o',exe,'-Wl,--start-group',*inputs,'-Wl,--end-group','-ldl','-pthread','-lm','-lz','-ldrm'],check=True)
r=subprocess.run(prefix+['timeout','90',exe],text=True,capture_output=True);(ROOT/'build/compute/native-contract.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr);r.check_returncode()

m=re.search(r'CSD_jobs=(\d+) CL_jobs=(\d+) BOs=(\d+) all freed',r.stdout)
assert m and int(m[1])==29 and int(m[2])>0
for ordinal in [1,2]:
    failure=subprocess.run(prefix+['timeout','30',exe,str(ordinal)],text=True,capture_output=True)
    (ROOT/f'build/compute/native-oom-{ordinal}.log').write_text(failure.stdout+'\n'+failure.stderr)
    failure.check_returncode();assert f'Compute allocation failure PASS: ordinal={ordinal}' in failure.stdout
(ROOT/'reports/compute-native-contract.json').write_text(json.dumps({'CSD_jobs':int(m[1]),'CL_jobs':int(m[2]),'BOs_freed':int(m[3]),'admission':'actual OS gpu_csd_check','allocation_failures':['private uniform BO','per-dispatch shared BO'],'GPU_execution':'fake completion; hardware readback is separate'},indent=2)+'\n')
