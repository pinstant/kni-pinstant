"""Inventory the BUILT ARM64 driver, including dependencies that block Pinstant."""
from pathlib import Path
import json,subprocess,re,sys,argparse
ROOT=Path(__file__).resolve().parents[1]
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def command(args):return subprocess.check_output(prefix+args,text=True)
parser=argparse.ArgumentParser();parser.add_argument('--profile',choices=['reference','pinstant-prep','pinstant-native'],default='reference');args=parser.parse_args()
suffix={'reference':'','pinstant-prep':'-prep','pinstant-native':'-native'}[args.profile]
result=json.loads((ROOT/f'build/mesa-aarch64{suffix}-result.json').read_text());driver=result['driver']
header=command(['readelf','-h',driver]);dynamic=command(['readelf','-d',driver])
relocations=command(['readelf','-r','--wide',driver]);segments=command(['readelf','-l','--wide',driver])
symbols=command(['nm','-D','--undefined-only',driver]);exports=command(['nm','-D','--defined-only',driver])
imports=sorted({line.split()[-1].split('@')[0] for line in symbols.splitlines() if line.strip()})
sdk=set()
for name in ['c','m','pin','pinv3d']:
    lib=ROOT/f'pinstant-sdk/lib/aarch64/lib{name}.a'
    if lib.exists():
        output=subprocess.check_output(['llvm-nm','--defined-only','--extern-only','--format=just-symbols',str(lib)],text=True,stderr=subprocess.DEVNULL)
        sdk.update(s for s in output.splitlines() if re.fullmatch(r'[A-Za-z_$][\w.$@]*',s))
missing=sorted(set(imports)-sdk)
report={**result,'machine':re.search(r'Machine:\s*(.+)',header).group(1),'needed_libraries':re.findall(r'Shared library: \[(.+?)\]',dynamic),
  'has_tls_segment':bool(re.search(r'^\s*TLS\s',segments,re.M)),
  'dynamic_relocations':sorted(set(re.findall(r'R_AARCH64_[A-Z0-9_]+',relocations))),
  'imports':imports,'not_in_current_sdk_libraries':missing,
  'exported_loader_entrypoints':[s.split()[-1] for s in exports.splitlines() if 'vk_icd' in s],
  'groups':{
    'drm':[s for s in missing if s.startswith('drm')],
    'threading':[s for s in missing if s.startswith(('pthread_','sem_','sched_','__tls_'))],
    'cpp_runtime':[s for s in missing if s.startswith(('_Z','__cxa','_Unwind','__gxx'))],
    'memory':[s for s in missing if s.startswith(('mmap','munmap','mprotect','madvise','posix_memalign'))],
    'loader':[s for s in missing if s.startswith(('dlopen','dlclose','dlsym','dladdr','dl_iterate'))],
  },
  'status':'ARM64 Linux build; not loadable as a Pinstant game. Native profile links buffer transport and an unselected CPU vk_sync backend; native discovery, queue/sync wiring, submission, WSI and freestanding runtime remain.'}
path=ROOT/f'reports/v3dv{suffix}-build.json';path.write_text(json.dumps(report,indent=2)+'\n')
if args.profile=='pinstant-native':
    bo_object=driver+'.p/v3dv_bo.c.o'
    bo_symbols=command(['nm','--undefined-only',bo_object])
    all_symbols=command(['nm','--defined-only',driver])
    expected=['pinstant_v3d_ioctl','pinstant_v3d_map']
    for name in expected:
        if not re.search(r'\b'+name+r'$',bo_symbols,re.M):
            raise SystemExit('Native BO integration missing: '+name)
        if not re.search(r'\b'+name+r'$',all_symbols,re.M):
            raise SystemExit('Native transport not linked: '+name)
    if not re.search(r'\bpinstant_v3d_init$',all_symbols,re.M):
        raise SystemExit('Native transport initializer was discarded')
    report['verified_native_bo_calls']=expected
    report['native_initializer_retained']=True
    for name in ['pinstant_vk_sync_type_init', 'pinstant_vk_sync_domain_init']:
        if not re.search(r'\b'+name+r'$',all_symbols,re.M):
            raise SystemExit('Native CPU sync backend not linked: '+name)
    report['native_cpu_sync_linked']=True
    report['native_cpu_sync_selected_for_devices']=False
    path.write_text(json.dumps(report,indent=2)+'\n')
print('Built machine:',report['machine'])
print('Dynamic dependencies:',', '.join(report['needed_libraries']))
print('TLS:',report['has_tls_segment'],'Relocations:',', '.join(report['dynamic_relocations']))
print('Imports:',len(imports),'not present in current SDK:',len(missing))
for group,items in report['groups'].items():print(group+':',', '.join(items))
print('Report:',path)
