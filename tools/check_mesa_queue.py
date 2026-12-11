"""Run real native Mesa queue submission with deterministic delayed OS fences."""
from pathlib import Path,PurePosixPath
import subprocess,sys,json,shlex,argparse
ROOT=Path(__file__).resolve().parents[1]
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def path(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
p=argparse.ArgumentParser();p.add_argument('--build-result',default='build/mesa-x86_64-native-result.json');p.add_argument('--wsi',action='store_true');p.add_argument('--trace-init',action='store_true');args=p.parse_args()
driver=json.loads((ROOT/args.build_result).read_text())['driver']
exe='/tmp/pinstant-mesa-'+('wsi' if args.wsi else 'queue')+'-test'
source='test_wsi_driver.c' if args.wsi else 'test_queue_driver.c'
build=str(PurePosixPath(driver).parents[3])
ninja=str(PurePosixPath(driver).parents[5]/'env/bin/ninja')
link=subprocess.check_output(prefix+[ninja,'-C',build,'-t','commands','src/broadcom/vulkan/libvulkan_broadcom.so'],text=True).splitlines()[-1]
inputs=[];whole=False
for token in shlex.split(link):
    if '--whole-archive' in token:whole=True;continue
    if '--no-whole-archive' in token:whole=False;continue
    if token.endswith(('.o','.a','.so')) and token!=driver and not token.endswith('libvulkan_broadcom.so'):
        name=str(PurePosixPath(build)/token) if not token.startswith('/') else token
        inputs+=['-Wl,--whole-archive',name,'-Wl,--no-whole-archive'] if whole else [name]
subprocess.run(prefix+['cc','-std=c11','-O1','-g','-Wall','-Wextra','-Werror',
    '-I'+path(ROOT/'pinstant-sdk/include'),'-c',path(ROOT/'graphics/mesa-native'/source),'-o',exe+'.o'],check=True)
trace=[]
if args.trace_init:
    subprocess.run(prefix+['cc','-std=c11','-D_POSIX_C_SOURCE=200809L','-O2','-Wall','-Wextra','-Werror',
        '-I'+path(ROOT/'pinstant-sdk/include'),'-c',path(ROOT/'native/vulkan-init-trace.c'),'-o',exe+'-trace.o'],check=True)
    trace=[exe+'-trace.o',*['-Wl,--wrap='+name for name in ['vk_device_init','vk_queue_enable_submit_thread','pthread_create',
        'v3dv_meta_clear_init','v3dv_meta_blit_init','v3dv_meta_texel_buffer_copy_init','v3dv_bo_cache_init',
        'v3dv_event_allocate_resources','v3dv_query_allocate_resources']]]
subprocess.run(prefix+['c++',exe+'.o',*trace,'-o',exe,'-Wl,--start-group',*inputs,'-Wl,--end-group','-ldl','-pthread','-lm','-lz','-ldrm'],check=True)
r=subprocess.run(prefix+['timeout','45',exe],text=True,capture_output=True)
(ROOT/('build/mesa-wsi-contract.log' if args.wsi else 'build/mesa-async-queue.log')).write_text(r.stdout+'\n'+r.stderr)
print(r.stdout);print(r.stderr);r.check_returncode()

if args.wsi:
    r=subprocess.run(prefix+['env','PINSTANT_TEST_ASYNC=1','timeout','45',exe],text=True,capture_output=True)
    (ROOT/'build/mesa-wsi-async-contract.log').write_text(r.stdout+'\n'+r.stderr)
    print(r.stdout);print(r.stderr);r.check_returncode()
