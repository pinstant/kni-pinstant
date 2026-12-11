"""Exercise the real SDK platform helper with an ABI mock, and cross-compile it."""
from pathlib import Path
import subprocess,sys
ROOT=Path(__file__).resolve().parents[1];SDK=ROOT/'pinstant-sdk';OUT=ROOT/'build';OUT.mkdir(exist_ok=True)
def run(args):subprocess.run([str(x) for x in args],cwd=ROOT,check=True)
exe=OUT/('platform-test.exe' if sys.platform=='win32' else 'platform-test')
run(['clang','-std=c11','-Wall','-Wextra','-Werror','-O2','-I',SDK/'include',SDK/'runtime/libpinv3d/platform.c',SDK/'tests/host/test_pinv3d.c','-o',exe])
run([exe])
resource=subprocess.check_output(['clang','-print-resource-dir'],text=True).strip()
run(['clang','--target=aarch64-none-elf','-mcpu=cortex-a72','-fPIE','-ffunction-sections','-fdata-sections','-nostdinc','-isystem',Path(resource)/'include','-isystem',SDK/'runtime/libc/include','-I',SDK/'include','-Wall','-Wextra','-Werror','-O2','-c',SDK/'runtime/libpinv3d/platform.c','-o',OUT/'pinv3d-platform-arm64.o'])
print('Real SDK freestanding ARM64 platform object: PASS (not a Vulkan driver).')
