"""Exercise the native adapter using pinned Mesa vk_sync and real PTH helpers."""
from pathlib import Path
import subprocess, sys
ROOT = Path(__file__).resolve().parents[1]
prefix = ['wsl', '-d', 'Ubuntu', '--exec'] if sys.platform == 'win32' else []
def linux(path):
    return subprocess.check_output(prefix + ['wslpath', '-u', str(path)], text=True).strip() if prefix else str(path)
root = linux(ROOT)
out = '/tmp/pinstant-mesa-sync'
subprocess.run(prefix + ['mkdir', '-p', out], check=True)
includes = ['graphics/mesa-native', 'pinstant-sdk/include', 'vendor/mesa/include', 'vendor/mesa/src']
flags = ['-std=c11', '-Wall', '-Wextra', '-Werror', '-g', '-O1', '-fno-pie', '-no-pie', '-fsanitize=address,undefined',
         '-fno-omit-frame-pointer', *['-I' + root + '/' + p for p in includes]]
subprocess.run(prefix + ['cc', *flags, '-Dmalloc=sync_test_malloc', '-Dcalloc=sync_test_calloc',
    '-Dfree=sync_test_free', '-c', root + '/graphics/mesa-native/pinstant_vk_sync.c', '-o', out + '/sync.o'], check=True)
subprocess.run(prefix + ['cc', *flags, root + '/graphics/mesa-native/test_vk_sync.c', out + '/sync.o',
    '-pthread', '-o', out + '/test'], check=True)
subprocess.run(prefix + ['timeout', '45', out + '/test'], check=True)

# Compile the same adapter against SDK libc on the actual freestanding target.
build = ROOT / 'build/mesa-sync'
build.mkdir(parents=True, exist_ok=True)
resource = subprocess.check_output(['clang', '-print-resource-dir'], text=True).strip()
subprocess.run(['clang', '--target=aarch64-none-elf', '-mcpu=cortex-a72', '-std=c11',
    '-ffreestanding', '-fPIE', '-fno-builtin', '-nostdinc', '-isystem', resource + '/include',
    '-isystem', str(ROOT / 'pinstant-sdk/runtime/libc/include'),
    *['-I' + str(ROOT / p) for p in includes], '-Wall', '-Wextra', '-Werror', '-O2',
    '-c', str(ROOT / 'graphics/mesa-native/pinstant_vk_sync.c'), '-o', str(build / 'sync.o')], check=True)
print('Native vk_sync freestanding ARM64 compile PASS; no Pi GPU execution claimed.')
