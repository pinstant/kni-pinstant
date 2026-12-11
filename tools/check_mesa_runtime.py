"""Prefix the real native POSIX adapter to test alongside host pthreads/libc."""
from pathlib import Path
import subprocess,sys,tempfile
ROOT=Path(__file__).resolve().parents[1]
if sys.platform=='win32':
    script=subprocess.check_output(['wsl','-d','Ubuntu','--exec','wslpath','-u',str(Path(__file__).resolve())],text=True).strip()
    raise SystemExit(subprocess.run(['wsl','-d','Ubuntu','--exec','python3',script]).returncode)
with tempfile.TemporaryDirectory(prefix='mesa-runtime-') as tmp:
    out=Path(tmp);obj=out/'runtime.o'
    flags=['-std=c11','-O1','-g','-fsanitize=address,undefined','-fno-omit-frame-pointer',
           '-fno-strict-aliasing','-Wall','-Wextra','-Werror','-I'+str(ROOT/'pinstant-sdk/include')]
    subprocess.run(['cc',*flags,'-c',str(ROOT/'graphics/mesa-native/pinstant_runtime.c'),'-o',str(obj)],check=True)
    names={line.split()[-1] for line in subprocess.check_output(['nm','-g','--defined-only',str(obj)],text=True).splitlines() if line.strip()}
    mapping=out/'map';mapping.write_text(''.join(f'{name} pin_{name}\n' for name in sorted(names)))
    subprocess.run(['objcopy','--redefine-syms='+str(mapping),str(obj)],check=True)
    exe=out/'test'
    subprocess.run(['cc',*flags,str(ROOT/'graphics/mesa-native/test_runtime.c'),str(obj),'-pthread','-o',str(exe)],check=True)
    subprocess.run(['timeout','45',str(exe)],check=True)
