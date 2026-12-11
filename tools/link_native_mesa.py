"""Attempt a static native Mesa link; retain exact unresolved dependencies.

Linux-built PIC objects share the AArch64 ABI. They are NOT a native driver
until every platform dependency is replaced and the SDK ELF check passes.
"""
from pathlib import Path
import json, subprocess, sys, shlex, re, argparse,hashlib
ROOT=Path(__file__).resolve().parents[1]
if sys.platform=='win32':
    script=subprocess.check_output(['wsl','-d','Ubuntu','--exec','wslpath','-u',str(Path(__file__).resolve())],text=True).strip()
    raise SystemExit(subprocess.run(['wsl','-d','Ubuntu','--exec','python3',script,*sys.argv[1:]]).returncode)
out=ROOT/'build/native-mesa';out.mkdir(parents=True,exist_ok=True)
sdk=ROOT/'pinstant-sdk'
parser=argparse.ArgumentParser()
parser.add_argument('--build-result',default='build/mesa-aarch64-native-result.json')
parser.add_argument('--triangle',action='store_true')
parser.add_argument('--library',action='store_true',help='Install the optional static Vulkan SDK library and headers')
parser.add_argument('--trace-init',action='store_true',help='Build a separate private archive with startup tracing; never install it into the SDK')
options=parser.parse_args()
result=json.loads((ROOT/options.build_result).read_text())
from native_mesa_profile import fingerprint,inputs
patches,overlay=inputs(ROOT)  # the library report lists these adapter sources
current_profile=fingerprint(ROOT,result.get('fingerprint_scheme','raw-v1'))
assert result.get('profile')=='pinstant-native' and result.get('patch_sha256')==current_profile, 'Stale Mesa profile: rebuild tools/build_v3dv.py --profile pinstant-native --arch aarch64'
driver=Path(result['driver']); build=driver.parents[3]
ninja=Path.home()/'.cache/pinstant-v3dv/env/bin/ninja'
commands=subprocess.check_output([str(ninja),'-C',str(build),'-t','commands','src/broadcom/vulkan/libvulkan_broadcom.so'],text=True)
tokens=shlex.split(commands.strip().splitlines()[-1])
inputs=[]
whole_inputs=set()
whole=False
for token in tokens:
    if token=='-Wl,--whole-archive': whole=True
    if token=='-Wl,--no-whole-archive': whole=False
    if token.endswith(('.o','.a')):
        p=(build/token).resolve()
        if p not in inputs:inputs.append(p)
        if whole:whole_inputs.add(p)
assert inputs and all(p.exists() for p in inputs)
(out/'mesa-inputs.json').write_text(json.dumps([str(p) for p in inputs],indent=2))
mesa_link=[]
for p in inputs:
    mesa_link+=['--whole-archive',str(p),'--no-whole-archive'] if p in whole_inputs else [str(p)]
resource=subprocess.check_output(['clang','-print-resource-dir'],text=True).strip()
flags=['--target=aarch64-none-elf','-mcpu=cortex-a72','-ffreestanding','-fPIE','-fno-builtin',
       '-fno-stack-protector','-ffunction-sections','-fdata-sections','-nostdinc',
       '-isystem',resource+'/include','-isystem',str(sdk/'runtime/libc/include'),
       '-I'+str(sdk/'include'),'-I'+str(ROOT/'vendor/mesa/include'),
       '-I'+str(ROOT/'graphics/mesa-native'),'-O2','-Wall','-Wextra','-Werror']
if options.triangle:
    flags+=['-DPINSTANT_VULKAN_TRIANGLE=1']
def compile_adapters(directory):
    objects=[]
    for name in ['pinstant_runtime.c','pinstant_compat.c','pinstant_compat.S']:
        obj=directory/(name+'.o')
        subprocess.run(['aarch64-linux-gnu-gcc','-std=c11','-O2','-fPIE','-fno-builtin',
            '-fno-stack-protector','-mno-outline-atomics','-fno-strict-aliasing',
            '-ffunction-sections','-fdata-sections','-I'+str(sdk/'include'),
            '-I'+str(ROOT/'graphics/mesa-native'),'-Wall','-Wextra','-Werror',
            '-c',str(ROOT/'graphics/mesa-native'/name),'-o',str(obj)],check=True)
        objects.append(obj)
    return objects
if options.library:
    import shutil,hashlib
    directory=ROOT/('build/native-vulkan-init-trace' if options.trace_init else 'build/native-vulkan-sdk');directory.mkdir(parents=True,exist_ok=True)
    platform=directory/'platform.o'
    subprocess.run(['clang',*flags,'-c',str(sdk/'runtime/libpinvulkan/platform.c'),'-o',str(platform)],check=True)
    objects=[platform,*compile_adapters(directory)]
    wraps=[]
    if options.trace_init:
        trace=directory/'trace.o'
        subprocess.run(['aarch64-linux-gnu-gcc','-std=c11','-D_POSIX_C_SOURCE=200809L','-O2','-fPIE','-fno-stack-protector','-mno-outline-atomics',
            '-I'+str(sdk/'include'),'-Wall','-Wextra','-Werror','-c',str(ROOT/'native/vulkan-init-trace.c'),'-o',str(trace)],check=True)
        objects.append(trace)
        wraps=['--wrap='+name for name in ['vk_device_init','vk_queue_enable_submit_thread','pthread_create',
            'v3dv_meta_clear_init','v3dv_meta_blit_init','v3dv_meta_texel_buffer_copy_init','v3dv_bo_cache_init',
            'v3dv_event_allocate_resources','v3dv_query_allocate_resources']]
    bundle=directory/'driver.o'
    subprocess.run(['ld.lld','-r','--strip-debug',*wraps,'-o',str(bundle),*[str(p) for p in objects],
        '--start-group',*mesa_link,'--end-group'],check=True)
    # Relocatable lld output can retain archive DWARF despite --strip-debug.
    subprocess.run(['aarch64-linux-gnu-objcopy','--strip-debug',str(bundle)],check=True)
    archive=directory/'libpinvulkan-trace.a' if options.trace_init else sdk/'lib/aarch64/libpinvulkan.a'
    subprocess.run(['aarch64-linux-gnu-ar','rcs',str(archive),str(bundle)],check=True)
    if options.trace_init:
        print('Private traced archive (SDK archive unchanged):',archive)
        raise SystemExit(0)
    headers=sdk/'include/vulkan';headers.mkdir(parents=True,exist_ok=True)
    header_hashes={}
    for name in ['vk_platform.h','vulkan_core.h','vulkan.h']:
        source=ROOT/'vendor/mesa/include/vulkan'/name
        if not (headers/name).exists() or source.read_bytes()!=(headers/name).read_bytes():
            shutil.copy2(source,headers/name)
        header_hashes[name]=hashlib.sha256(source.read_bytes()).hexdigest()
    video=sdk/'include/vk_video';video.mkdir(parents=True,exist_ok=True)
    for source in sorted((ROOT/'vendor/mesa/include/vk_video').glob('*.h')):
        target=video/source.name
        if not target.exists() or source.read_bytes()!=target.read_bytes():shutil.copy2(source,target)
        header_hashes['vk_video/'+source.name]=hashlib.sha256(source.read_bytes()).hexdigest()
    subprocess.run([sys.executable,str(ROOT/'tools/build_vulkan_notices.py')],check=True)
    report={'scope':'Optional static native SDK driver; final applications still require SDK ELF validation',
        'mesa_build':result,'library_sha256':hashlib.sha256(archive.read_bytes()).hexdigest(),
        'headers_sha256':header_hashes,'profile':'experimental incomplete Vulkan; native fence-backed HVS presentation'}
    adapter_sources=['graphics/mesa-native/'+n for n in ['pinstant_runtime.c','pinstant_runtime.h','pinstant_compat.c','pinstant_compat.S']]+['pinstant-sdk/runtime/libpinvulkan/platform.c']
    adapter_sources+=sorted({p.relative_to(ROOT).as_posix() for p in patches+[p for p,dest in overlay]})
    report['adapter_sources_sha256']={name:hashlib.sha256((ROOT/name).read_bytes()).hexdigest() for name in adapter_sources}
    (ROOT/'reports/native-vulkan-sdk.json').write_text(json.dumps(report,indent=2)+'\n')
    (directory/'manifest.json').write_text(json.dumps(report,indent=2)+'\n')
    print('Installed optional native SDK library:',archive)
    raise SystemExit(0)
subprocess.run(['clang',*flags,'-c',str(ROOT/'native/vulkan-probe.c'),'-o',str(out/'probe.o')],check=True)
subprocess.run(['clang',*flags,'-c',str(sdk/'runtime/libpin/start.c'),'-o',str(out/'start.o')],check=True)
native_objects=[out/'probe.o',out/'start.o']
if options.triangle:
    import struct
    declarations=[]
    for stage in ['vert','frag']:
        spv=out/f'triangle.{stage}.spv'
        subprocess.run(['glslangValidator','-V','--target-env','vulkan1.0',
            str(ROOT/f'graphics/shaders/triangle.{stage}'),'-o',str(spv)],check=True)
        data=spv.read_bytes();words=struct.unpack('<'+'I'*(len(data)//4),data)
        declarations.append(f'static const uint32_t triangle_{stage}_spv[] = {{'+','.join(hex(w) for w in words)+'};')
    (out/'triangle_spirv.h').write_text('\n'.join(declarations)+'\n')
    subprocess.run(['clang',*flags,'-DPINSTANT_NATIVE_VULKAN=1','-I'+str(out),
        '-c',str(ROOT/'graphics/host/offscreen.c'),'-o',str(out/'triangle.o')],check=True)
    native_objects.append(out/'triangle.o')
native_objects+=compile_adapters(out)
libs=[sdk/'lib/aarch64'/f'lib{n}.a' for n in ['pinthread','pin','c','m']]
args=['-pie','--no-dynamic-linker','-z','max-page-size=4096','--gc-sections','--pack-dyn-relocs=none',
      '--strip-debug',
      '--error-limit=0','-T',str(sdk/'ldscripts/pinstant.ld'),'-o',str(out/'game.elf'),
      *[str(p) for p in native_objects],'--start-group',
      # Mesa dispatch tables deliberately use weak references. Preserve the
      # reference link's archive inclusion, or valid entrypoints become NULL.
      *mesa_link,
      *[str(p) for p in libs],'--end-group']
(out/'link.rsp').write_text('\n'.join(shlex.quote(x) for x in args))
linked=subprocess.run(['ld.lld','@'+str(out/'link.rsp')],text=True,stdout=subprocess.PIPE,stderr=subprocess.STDOUT)
(out/'link.log').write_text(linked.stdout)
missing=sorted(set(re.findall(r'undefined symbol: (.+)',linked.stdout)))
report={'scope':'Actual static link of ARM64 Mesa objects against SDK; no Linux libc/DRM linkage',
        'mesa_build':result,'link_passed':linked.returncode==0,'unresolved_symbols':missing,
        'log':'build/native-mesa/link.log','input_manifest':'build/native-mesa/mesa-inputs.json'}
(ROOT/'reports/native-mesa-link.json').write_text(json.dumps(report,indent=2)+'\n')
print('Static native Mesa link:', 'PASS' if not linked.returncode else 'NOT READY')
print('Unresolved symbols:',len(missing))
print(', '.join(missing))
if linked.returncode: print(linked.stdout[-2000:]);raise SystemExit(1)
defined={line.split()[-1] for line in subprocess.check_output(
    ['aarch64-linux-gnu-nm','--defined-only',str(out/'game.elf')],text=True).splitlines() if line.strip()}
required=['vk_common_GetPhysicalDeviceProperties2','vk_common_GetPhysicalDeviceFeatures2',
          'v3dv_GetPhysicalDeviceMemoryProperties2','v3dv_GetPhysicalDeviceQueueFamilyProperties2',
          'v3dv_CreateDevice','v3dv_CreateGraphicsPipelines']
absent=sorted(set(required)-defined)
report['required_dispatch_symbols']={name:name in defined for name in required}
(ROOT/'reports/native-mesa-link.json').write_text(json.dumps(report,indent=2)+'\n')
if absent:raise SystemExit('Required native dispatch definitions absent: '+', '.join(absent))
subprocess.run([sys.executable,str(sdk/'tools/pin.py'),'check',str(out/'game.elf')],check=True)
