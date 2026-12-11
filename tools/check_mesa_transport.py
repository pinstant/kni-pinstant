"""Test native transport against the actual pinned Mesa DRM structures on Linux."""
from pathlib import Path
import subprocess, sys
from mesa_headers import prepare
ROOT = Path(__file__).resolve().parents[1]
prefix = ['wsl', '-d', 'Ubuntu', '--exec'] if sys.platform == 'win32' else []
def path(p):
    return subprocess.check_output(prefix+['wslpath', '-u', str(p)], text=True).strip() if prefix else str(p)
root = path(ROOT)
exe = '/tmp/pinstant-mesa-transport-test'
sources = ['graphics/mesa-native/pinstant_v3d.c', 'graphics/mesa-native/test_transport.c',
           'pinstant-sdk/runtime/libpinv3d/platform.c']
includes = ['graphics/mesa-native', 'pinstant-sdk/include', 'vendor/mesa/include']
subprocess.run(prefix+['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2',
    *['-I'+root+'/'+p for p in includes], *[root+'/'+p for p in sources], '-o', exe], check=True)
subprocess.run(prefix+[exe], check=True)
native = prepare(ROOT, ROOT/'build/mesa-transport-headers')
native_inc = path(native)
outputs = []
for name, extra in [('linux', []), ('native', ['-DPINSTANT_NATIVE_FREESTANDING=1', '-I'+native_inc])]:
    subprocess.run(prefix+['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', *extra,
        *['-I'+root+'/'+p for p in includes], root+'/graphics/mesa-native/test_drm_wire.c',
        '-o', exe+'-'+name], check=True)
    outputs.append(subprocess.check_output(prefix+[exe+'-'+name],text=True))
assert outputs[0] == outputs[1], outputs
subprocess.run(prefix+['cc', '-std=c11', '-Wall', '-Wextra', '-Werror', '-O2',
    '-DPINSTANT_NATIVE_FREESTANDING=1', '-I'+native_inc,
    *['-I'+root+'/'+p for p in includes], *[root+'/'+p for p in sources], '-o', exe+'-native'], check=True)
subprocess.run(prefix+[exe+'-native'], check=True)
print('DRM structures/ioctl numbers match Linux wire ABI; native header branch PASS.')
