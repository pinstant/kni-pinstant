"""Build a bare native worker diagnostic with a deliberately small v1 prefix."""
from pathlib import Path
import subprocess, shutil, sys, json, importlib.util
from mesa_headers import prepare
ROOT=Path(__file__).resolve().parents[1]
OUT=ROOT/'build/thread-probe';OUT.mkdir(parents=True,exist_ok=True)
SDK=ROOT/'pinstant-sdk'
headers=prepare(ROOT,OUT/'native-headers')
def run(args): subprocess.run([str(x) for x in args],check=True,cwd=ROOT)
resource=Path(subprocess.check_output(['clang','-print-resource-dir'],text=True).strip())
flags=['--target=aarch64-none-elf','-mcpu=cortex-a72','-ffreestanding','-fPIE',
       '-fno-stack-protector','-fno-builtin','-ffunction-sections','-fdata-sections',
       '-DPINSTANT_NATIVE_FREESTANDING=1','-I',headers,
       '-nostdinc','-isystem',resource/'include','-isystem',SDK/'runtime/libc/include',
       '-Wall','-Wextra','-Werror','-O2','-I',SDK/'include',
       '-I',ROOT/'graphics/mesa-native','-I',ROOT/'vendor/mesa/include',
       '-I',ROOT/'vendor/mesa/src']
sources=[ROOT/'native/thread-probe.c',SDK/'runtime/libc/stdlib.c',
         SDK/'runtime/libc/string.c',SDK/'runtime/libpinthread/libc_threads.c',
         ROOT/'graphics/mesa-native/pinstant_vk_sync.c',
         ROOT/'graphics/mesa-native/pinstant_v3d.c',SDK/'runtime/libpinv3d/platform.c']
objects=[]
for i,source in enumerate(sources):
    obj=OUT/f'probe-{i}.o';objects.append(obj)
    run(['clang',*flags,'-c',source,'-o',obj])
run([shutil.which('ld.lld.exe') or shutil.which('ld.lld'),'-pie','--no-dynamic-linker',
     '-z','max-page-size=4096','--gc-sections','--pack-dyn-relocs=none',
     '-T',SDK/'ldscripts/pinstant.ld',*objects,'-o',OUT/'game.elf'])
run([sys.executable,SDK/'tools/pin.py','check',OUT/'game.elf'])
spec=importlib.util.spec_from_file_location('thread_probe_pin',SDK/'tools/pin.py')
pin=importlib.util.module_from_spec(spec);spec.loader.exec_module(pin)
project=json.loads((ROOT/'pin.json').read_text())
project['manifest'].update(id='org.pinstant.native-thread-probe',
    title='Native Thread Probe',type='game',version=5,version_name='0.5-main-dispatch',
    description='Private native worker diagnostic. Requires the experimental worker kernel. No store release.',
    suspend='none')
project['build']={'media_dir':str(ROOT/'media'),'libs':[],
                  'licenses':['LICENSE'],'abi_min_minor':0}
shutil.copyfile(ROOT/'LICENSE',OUT/'LICENSE')
pin.stage(str(OUT),project,str(OUT/'game.elf'))
package,_=pin.pinpkg.build_package(str(OUT/'build/pkg'),str(ROOT/'dist'))
print('Private diagnostic package:',package)
print('Native thread probe built and checked; NOT executed on the Pi.')
