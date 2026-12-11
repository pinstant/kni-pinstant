"""Run SDL/PTH synchronization and retirement over real concurrent host threads."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1];prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def linux(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
base=ROOT/'ports/vkquake';objects=[]
for n,(path,emulated) in enumerate([('src/tls.c',False),('src/main_call.c',False),('src/sdl_threads.c',False),('test/tls_values.c',True),('test/sdl_threads_host.c',False)]):
 obj='/tmp/pinstant-vkquake-threads-'+str(n)+'.o';objects.append(obj)
 flags=['clang','-std=c11','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined','-I'+linux(base/'include'),'-I'+linux(ROOT/'pinstant-sdk/include'),'-I'+linux(ROOT/'vendor/sdl2/include')]
 if emulated:flags+=['-femulated-tls']
 subprocess.run(prefix+flags+['-c',linux(base/path),'-o',obj],check=True)
exe='/tmp/pinstant-vkquake-threads-test';subprocess.run(prefix+['clang',*objects,'-fsanitize=address,undefined','-pthread','-o',exe],check=True)
r=subprocess.run(prefix+[exe],text=True,capture_output=True,timeout=40);print(r.stdout);print(r.stderr);r.check_returncode();assert 'vkQuake SDL threads PASS' in r.stdout
(ROOT/'reports/vkquake-threads.json').write_text(json.dumps({'result':'PASS','scope':'host pthread/futex provider; native SDL/PTH adapter, not OS scheduling validation','checks':['deferred creation','unique non-null OS worker identity for native Mesa pthread_self','recursive mutex ownership','condition timeout and broadcast','40000 concurrent increments','semaphore accounting and overflow','detached workers retained until joined','worker TLS retired after join'],'sanitizers':['address','undefined']},indent=2)+'\n')
