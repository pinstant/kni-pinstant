"""Compile and execute meaningful host contracts, then compile the Pi bootstrap."""
from pathlib import Path
import argparse,json,subprocess,sys
ROOT=Path(__file__).resolve().parents[1]
def run(args):subprocess.run([str(x) for x in args],cwd=ROOT,check=True)
arg=argparse.ArgumentParser();arg.add_argument('--package',action='store_true');arg.add_argument('--aot-host',action='store_true');opts=arg.parse_args()
bflat=ROOT/'build/toolchain/bflat/bflat.exe'
if not bflat.exists():raise SystemExit('Run python tools/setup.py first.')
run(['dotnet','run','--project','host/ManagedContract','-c','Release'])
base=[bflat,'build','managed/InteropProof.cs','--stdlib','Zero','--target','Shared','-c','-i','pinstant_probe','--no-debug-info','--no-reflection','--deterministic']
run(base+['--os','windows','--arch','x64','-i','kernel32','-o','build/host-managed.obj'])
run(['clang','-O2','host/bootstrap-harness.c','build/host-managed.obj','-lkernel32','-o','build/bootstrap-host.exe'])
run([ROOT/'build/bootstrap-host.exe'])
run(base+['--os','linux','--arch','arm64','-i','libSystem.Native','-o','build/managed.o'])
imports=subprocess.check_output(['llvm-nm','-u','build/managed.o'],cwd=ROOT,text=True)
expected={'RhpCheckedAssignRefArm64','SystemNative_Abort','SystemNative_Malloc','probe_add','probe_record'}
actual={line.split()[-1] for line in imports.splitlines() if line.strip()}
if actual!=expected:raise SystemExit(f'Bootstrap imports changed: {actual ^ expected}')
print('ARM64 bootstrap imports match the explicit native bridge. GC and caught exceptions remain UNIMPLEMENTED on Pi.')
if opts.aot_host:
    run(['dotnet','publish','host/ManagedContract','-c','Release','-r','win-x64','-p:PublishAot=true','-o','build/host-aot'])
    run([ROOT/'build/host-aot/ManagedContract.exe'])
if opts.package:run([sys.executable,'-u','pinstant-sdk/tools/pin.py','package','.'])
