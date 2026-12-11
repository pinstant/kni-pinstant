"""Test compiler-generated emulated TLS against the native context provider."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1];prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def linux(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
base=ROOT/'ports/vkquake';objects=[]
for name,source,emulated in [('provider',base/'src/tls.c',False),('values',base/'test/tls_values.c',True),('test',base/'test/tls_host.c',False)]:
 obj='/tmp/pinstant-vkquake-tls-'+name+'.o';objects.append(obj)
 cmd=['clang','-std=c11','-D_POSIX_C_SOURCE=200112L','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+linux(base/'include'),'-I'+linux(ROOT/'pinstant-sdk/include')]
 if emulated:cmd+=['-femulated-tls']
 subprocess.run(prefix+cmd+['-c',linux(source),'-o',obj],check=True)
exe='/tmp/pinstant-vkquake-tls-test';subprocess.run(prefix+['clang',*objects,'-fsanitize=address,undefined','-pthread','-o',exe],check=True)
r=subprocess.run(prefix+[exe],text=True,capture_output=True,timeout=30);print(r.stdout);print(r.stderr);r.check_returncode();assert 'vkQuake TLS PASS' in r.stdout
(ROOT/'reports/vkquake-tls.json').write_text(json.dumps({'result':'PASS','checks':['actual Clang emulated TLS access','initialized and zero TLS','64-byte alignment','four concurrent contexts','generation reuse resets templates','refuse shutdown before joined TLS retirement','main TLS retained across workers'],'sanitizers':['address','undefined']},indent=2)+'\n')
