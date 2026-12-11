"""Record actual ARM64 runtime dependencies. This does not claim a runtime port."""
from pathlib import Path
import json,re,subprocess
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'build';OUT.mkdir(exist_ok=True)
compiler=OUT/'toolchain/bflat/bflat.exe'
subprocess.run([str(compiler),'build','managed/RuntimeContract.cs','managed/ThreadedContract.cs','--stdlib','DotNet','--os','linux','--arch','arm64','--target','Shared','-c','-o','build/full-runtime.o','--no-debug-info','--no-reflection','--no-globalization','--no-stacktrace-data','--deterministic'],cwd=ROOT,check=True)
def symbols(path,defined=False):
    args=['llvm-nm','--defined-only' if defined else '--undefined-only','--extern-only','--format=just-symbols',str(path)]
    result=subprocess.check_output(args,cwd=ROOT,text=True,stderr=subprocess.DEVNULL)
    return {s.strip() for s in result.splitlines() if re.fullmatch(r'[A-Za-z_$][\w.$@]*',s.strip())}
native=OUT/'toolchain/bflat/lib/linux/arm64/glibc'
archives=[native/'libRuntime.WorkstationGC.a',native/'libSystem.Native.a',native/'libstdc++compat.a']
undefined=symbols(OUT/'full-runtime.o');defined=set()
for archive in archives:undefined|=symbols(archive);defined|=symbols(archive,True)
external=sorted(undefined-defined)
relocations=subprocess.check_output(['llvm-readobj','--relocations',str(archives[0])],text=True)
tls=sorted(set(re.findall(r'R_AARCH64_TLS\w+',relocations)))
report={
    'scope':'Conservative archive-wide dependency inventory, not a reachable final-link requirement list.',
    'toolchain':'bflat 8.0.2 MIT binary distribution; bootstrap/audit only, not selected production runtime',
    'target':'AArch64 Linux object used to expose assumptions; not a Linux compatibility target',
    'contract':'managed/RuntimeContract.cs',
    'managed_object_imports':sorted(symbols(OUT/'full-runtime.o')),
    'native_runtime_tls_relocations':tls,
    'archive_external_symbols':external,
    'categories':{
      'threads_and_sync':[s for s in external if s.startswith(('pthread_','sem_','sched_'))],
      'virtual_memory':[s for s in external if s in ('mmap','munmap','mprotect','madvise','sysconf','getpagesize','mremap')],
      'signals':[s for s in external if s.startswith(('sig','kill','raise'))],
      'loader_and_tls':[s for s in external if s.startswith(('dl','__tls_','_Unwind_'))],
    },
    'pinstant_bootstrap':'Native bootstrap passes ELF/package validation; no GC or EH.',
    'pinstant_full_runtime':'NOT PORTED. No GC, EH or KNI success claimed.'
}
(OUT/'runtime-audit.json').write_text(json.dumps(report,indent=2)+'\n')
print('Managed imports:',len(report['managed_object_imports']))
print('Native archive external symbols:',len(external))
print('TLS relocations:',', '.join(tls))
for name,items in report['categories'].items():print(name+':',', '.join(items))
print('Report:',OUT/'runtime-audit.json')
