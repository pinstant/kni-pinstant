"""Check Linux/WSL build prerequisites and create a project-specific build venv."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1]
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def run(args):return subprocess.run(prefix+args,check=True,capture_output=True,text=True)
probe=run(['python3','-c','import shutil,json,importlib.util;from pathlib import Path;print(json.dumps({"home":str(Path.home()),"missing":[x for x in ["cc","c++","aarch64-linux-gnu-gcc","aarch64-linux-gnu-g++","pkg-config","bison","flex","glslangValidator"] if not shutil.which(x)],"python_missing":[x for x in ["mako","yaml","packaging"] if not importlib.util.find_spec(x)]}))'])
info=json.loads(probe.stdout)
if info['missing'] or info['python_missing']:
    print(json.dumps(info,indent=2))
    raise SystemExit('Install the documented Linux prerequisites first; this script does not modify system packages.')
env=info['home']+'/.cache/pinstant-v3dv/env'
run(['python3','-m','venv','--system-site-packages',env])
print(run([env+'/bin/python','-m','pip','install','meson==1.10.1','ninja==1.13.0']).stdout)
print('Mesa build environment:',env)
