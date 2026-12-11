"""Check native SDL translation and audio accounting without a GPU or TV."""
from pathlib import Path
import subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1];prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def linux(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
base=ROOT/'ports/vkquake';exe='/tmp/pinstant-vkquake-platform-test'
flags=['clang','-std=c11','-D_POSIX_C_SOURCE=200809L','-O1','-g','-Wall','-Wextra','-Werror','-fsanitize=address,undefined']
flags+=['-I'+linux(p) for p in [base/'include',ROOT/'pinstant-sdk/include',ROOT/'vendor/sdl2/include',ROOT/'build/vkquake-engine/generated']]
subprocess.run(prefix+flags+[*[linux(base/p) for p in ['src/sdl_platform.c','src/main_call.c','src/stdio.c','test/sdl_platform_host.c']],'-o',exe],check=True)
r=subprocess.run(prefix+[exe],text=True,capture_output=True,timeout=20);print(r.stdout);print(r.stderr);r.check_returncode();assert 'vkQuake SDL platform PASS' in r.stdout
(ROOT/'reports/vkquake-platform-adapter.json').write_text(json.dumps({'result':'PASS','scope':'native adapter over fake OS; no GPU pixels, physical controller or audible sound validated','checks':['OS-reported application CPU count','native display mode and logical resize','Vulkan extension/surface requests','keyboard scancode and text separation','mouse button remapping and filter','focus lifecycle','sparse controller slot to dense device index','unavailable rumble reported honestly','U8 to S16 conversion','partial and zero audio writes retain remaining samples','bounded audio refill bridges twenty 100ms render frames','audio pause, lock and high-water guard'],'sanitizers':['address','undefined']},indent=2)+'\n')
