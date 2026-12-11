"""Exercise native file marshalling with concurrent workers and real host files."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1]
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def linux(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
base=ROOT/'ports/vkquake';exe='/tmp/pinstant-vkquake-stdio-test'
subprocess.run(prefix+['clang','-std=c11','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+linux(base/'include'),'-I'+linux(ROOT/'pinstant-sdk/include'),*[linux(base/p) for p in ['src/main_call.c','src/stdio.c','test/stdio_host.c']],'-pthread','-o',exe],check=True)
directory=subprocess.check_output(prefix+['mktemp','-d','/tmp/vq-stdio.XXXXXXXX'],text=True).strip()
try:
 r=subprocess.run(prefix+[exe,directory],text=True,capture_output=True,timeout=30)
 print(r.stdout);print(r.stderr);r.check_returncode();assert 'vkQuake stdio PASS' in r.stdout
finally:
 # Only empty harness directories are removed; no recursive cleanup.
 subprocess.run(prefix+['rmdir',directory],check=True)
(ROOT/'reports/vkquake-stdio.json').write_text(json.dumps({'result':'PASS','scope':'host libc, native main-call adapter; not SD filesystem validation','checks':['main context execution','two concurrent callers','variadic scans across synchronous callback','large formatted writes','binary element counts','seek and EOF','stat and fstat','rename and removal','per-caller errno and main errno preservation'],'sanitizers':['address','undefined']},indent=2)+'\n')
