"""Check real timing wrappers using a deterministic clock, without a GPU."""
from pathlib import Path
import subprocess,sys
ROOT=Path(__file__).resolve().parents[1]
prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
def linux(path):
 return subprocess.check_output(prefix+['wslpath','-u',str(path)],text=True).strip() if prefix else str(path)
fixture=ROOT/'build/vkquake-engine/profile-fixture';fixture.mkdir(parents=True,exist_ok=True)
(fixture/'quakedef.h').write_text('#include "vq_engine_vk.h"\ntypedef struct {const char *name,*string;int flags;float value;} cvar_t;\n#define CVAR_ARCHIVE 1\n#define CLAMP(a,x,b) ((x)<(a)?(a):(x)>(b)?(b):(x))\nvoid Cvar_RegisterVariable(cvar_t *);\nvoid Sys_Printf(const char *,...);\n')
exe='/tmp/pinstant-vkquake-profile-test'
includes=[fixture,ROOT/'ports/vkquake/include',ROOT/'pinstant-sdk/include',ROOT/'graphics/mesa-native',ROOT/'build/vkquake-engine/generated']
subprocess.run(prefix+['clang','-std=c11','-O1','-g','-fno-pie','-no-pie','-Wall','-Wextra','-Werror','-Wno-missing-field-initializers','-fsanitize=address,undefined',
 *['-I'+linux(p) for p in includes],linux(ROOT/'ports/vkquake/src/profile.c'),linux(ROOT/'ports/vkquake/test/profile_host.c'),'-o',exe],check=True)
subprocess.run(prefix+[exe],check=True)
