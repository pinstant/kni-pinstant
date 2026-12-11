"""Build pinned Mesa reference or isolated port profiles on Linux/WSL."""
from pathlib import Path
import argparse, subprocess, sys, json, hashlib, time
from contextlib import contextmanager
ROOT=Path(__file__).resolve().parents[1]
PIN='6be233ccd4e4d24ffa8db6530c67729d2027a21c'
parser=argparse.ArgumentParser()
parser.add_argument('--configure-only',action='store_true')
parser.add_argument('--jobs',type=int,default=4)
parser.add_argument('--arch',choices=['x86_64','aarch64'],default='x86_64')
parser.add_argument('--profile',choices=['reference','pinstant-prep','pinstant-native'],default='reference')
args=parser.parse_args()
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def output(command):return subprocess.check_output(prefix+command,text=True).strip()
def linux(path):
    return output(['wslpath','-u',str(path.resolve())]) if prefix else str(path.resolve())
def run(command,log):
    with open(log,'w',encoding='utf-8') as stream:
        result=subprocess.run(prefix+command,cwd=ROOT,stdout=stream,stderr=subprocess.STDOUT)
    tail=Path(log).read_text(errors='replace')[-6500 if result.returncode else -2200:]
    print(tail,flush=True)
    if result.returncode:raise SystemExit(result.returncode)
@contextmanager
def preparation_lock():
    # Both architectures use one extracted/patched tree. Atomic mkdir also
    # coordinates Windows and Linux callers sharing this checkout.
    lock=ROOT/'build'/'.mesa-source-preparation'
    deadline=time.monotonic()+180
    while True:
        try:lock.mkdir();break
        except FileExistsError:
            if time.monotonic()>=deadline:raise SystemExit('Mesa preparation is still locked: '+str(lock))
            time.sleep(.2)
    try:yield
    finally:lock.rmdir()

source=ROOT/'vendor/mesa'
if subprocess.check_output(['git','-C',str(source),'rev-parse','HEAD'],text=True).strip()!=PIN:
    raise SystemExit('Mesa source pin differs from the audited revision')
if subprocess.check_output(['git','-C',str(source),'status','--porcelain'],text=True).strip():
    raise SystemExit('Reference build requires clean upstream Mesa source')
home=output(['python3','-c','from pathlib import Path;print(Path.home())'])
cache=home+'/.cache/pinstant-v3dv'
env=cache+'/env'
work=cache+'/'+PIN[:12]
src=work+'/source'
out=work+('/reference' if args.arch=='x86_64' else '/arm64-reference')
patch=ROOT/'graphics/mesa-patches/0001-pinstant-port-profile.patch'
patch_hash=None
patches=[patch]
native=args.profile=='pinstant-native'
overlay=[]
if native:
    from native_mesa_profile import inputs
    patches,overlay=inputs(ROOT)
if args.profile!='reference':
    from native_mesa_profile import fingerprint_files, FINGERPRINT_SCHEME
    patch_hash=fingerprint_files(patches,overlay)
    work+=('-native-' if native else '-prep-')+patch_hash[:10]
    src=work+'/source';out=work+'/'+args.arch
archive=ROOT/'build/mesa-source.tar'
marker=src+('/.pinstant-patch-applied' if args.profile!='reference' else '/meson.build')
with preparation_lock():
    if args.profile!='reference' and output(['python3','-c','from pathlib import Path;import sys;p=Path(sys.argv[1]);print(p.read_text() if p.exists() else "missing")',marker]) not in ('missing',patch_hash):
        raise SystemExit('Cached source was modified for port development; a clean cache is required for this exact key')
    if output(['python3','-c','import os,sys;print(os.path.isfile(sys.argv[1]))',marker])!='True':
        subprocess.run(['git','-C',str(source),'archive','--format=tar','--output='+str(archive),'HEAD'],check=True)
        run(['python3','-c','import pathlib,subprocess,sys;p=pathlib.Path(sys.argv[1]);p.mkdir(parents=True,exist_ok=True);subprocess.run(["tar","-xf",sys.argv[2],"-C",str(p)],check=True)',src,linux(archive)],ROOT/'build/mesa-extract.log')
        if args.profile!='reference':
            # git archive on a Windows host may honor CRLF attributes. Normalize the
            # two patched Meson files in the isolated copy, leaving upstream intact.
            run(['python3','-c','from pathlib import Path;import sys;p=Path(sys.argv[1]);[(f.write_bytes(f.read_bytes().replace(b"\\r\\n",b"\\n"))) for f in p.rglob("*") if f.is_file() and (f.suffix in (".c", ".h") or f.name in ("meson.build","meson.options"))]',src],ROOT/'build/mesa-normalize.log')
            for i, patch_file in enumerate(patches):
                run(['patch','-d',src,'-p1','-i',linux(patch_file)],ROOT/f'build/mesa-patch-{i}.log')
            if overlay:
                manifest=ROOT/'build/mesa-overlay.json'
                manifest.write_text(json.dumps([(linux(p),src+'/'+dest) for p,dest in overlay]))
                run(['python3','-c','from pathlib import Path;import shutil,sys,json;items=json.loads(Path(sys.argv[1]).read_text());[(Path(dst).parent.mkdir(parents=True,exist_ok=True),shutil.copyfile(src,dst)) for src,dst in items]',linux(manifest)],ROOT/'build/mesa-overlay.log')
            run(['python3','-c','from pathlib import Path;import sys;Path(sys.argv[1]).write_text(sys.argv[2])',marker,patch_hash],ROOT/'build/mesa-patch-marker.log')
    if native:
        run(['python3','-c','from pathlib import Path;import sys;p=Path(sys.argv[1]);s="#define PINSTANT_NATIVE_BUILD_ID "+chr(34)+sys.argv[2]+chr(34)+chr(10);p.write_text(s) if not p.exists() or p.read_text()!=s else None',src+'/src/broadcom/pinstant/pinstant_build_id.h',patch_hash],ROOT/'build/mesa-build-id.log')
base=['env','PATH='+env+'/bin:/usr/local/bin:/usr/bin:/bin','MESA_GIT_SHA1_OVERRIDE='+PIN,env+'/bin/python','-m','mesonbuild.mesonmain']
if output(['python3','-c','import os,sys;print(os.path.isfile(sys.argv[1]))',out+'/build.ninja'])!='True':
    options=['-Dplatforms=','-Dgallium-drivers=','-Dvulkan-drivers=broadcom','-Dopengl=false','-Dgles1=disabled','-Dgles2=disabled','-Degl=disabled','-Dglx=disabled','-Dgbm=disabled','-Dllvm=disabled','-Dzstd=disabled','-Dxmlconfig=disabled','-Dbuild-tests=false','-Dtools=','-Dlibunwind=disabled']
    if args.arch=='aarch64':options+=['--cross-file',linux(ROOT/'graphics/toolchains/aarch64-linux.ini'),'--force-fallback-for=libdrm','-Dallow-fallback-for=libdrm','-Dzlib=disabled','-Dexpat=disabled','-Dshader-cache=disabled']
    if args.profile!='reference':options+=['-Dpinstant-port=true']
    if native:options+=['-Dpinstant-native-transport=true']
    run(base+['setup',out,src,*options],ROOT/f'build/mesa-{args.arch}-{args.profile}-configure.log')
if not args.configure_only:
    run(base+['compile','-C',out,'-j',str(args.jobs),'vulkan_broadcom'],ROOT/f'build/mesa-{args.arch}-{args.profile}-compile.log')
    result={'scope':f'Linux {args.arch} {args.profile} build, NOT Pinstant freestanding','mesa_commit':PIN,'profile':args.profile,'patch_sha256':patch_hash,'driver':out+'/src/broadcom/vulkan/libvulkan_broadcom.so'}
    if args.profile!='reference':result['fingerprint_scheme']=FINGERPRINT_SCHEME
    suffix='' if args.profile=='reference' else ('-native' if native else '-prep')
    (ROOT/f'build/mesa-{args.arch}{suffix}-result.json').write_text(json.dumps(result,indent=2)+'\n')
