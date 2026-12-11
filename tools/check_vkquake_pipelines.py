"""Compile vkQuake SPIR-V through the actual Pinstant Mesa profile, without GPU execution."""
from pathlib import Path, PurePosixPath
import json
import argparse
import hashlib
import shlex
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
prefix = ['wsl', '-d', 'Ubuntu', '--exec'] if sys.platform == 'win32' else []


def linux(path):
    return subprocess.check_output(prefix + ['wslpath', '-u', str(path)], text=True).strip() if prefix else str(path)


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--arch', choices=['x86_64', 'aarch64'], default='x86_64')
args = parser.parse_args()
driver = json.loads((ROOT / f'build/mesa-{args.arch}-native-result.json').read_text())['driver']
build = str(PurePosixPath(driver).parents[3])
ninja = str(PurePosixPath(driver).parents[5] / 'env/bin/ninja')
link = subprocess.check_output(prefix + [ninja, '-C', build, '-t', 'commands',
    'src/broadcom/vulkan/libvulkan_broadcom.so'], text=True).splitlines()[-1]
inputs = []
whole = False
for token in shlex.split(link):
    if '--whole-archive' in token:
        whole = True
        continue
    if '--no-whole-archive' in token:
        whole = False
        continue
    if token.endswith(('.o', '.a', '.so')) and token != driver and not token.endswith('libvulkan_broadcom.so'):
        name = str(PurePosixPath(build) / token) if not token.startswith('/') else token
        inputs += ['-Wl,--whole-archive', name, '-Wl,--no-whole-archive'] if whole else [name]

exe = '/tmp/pinstant-vkquake-pipelines-' + args.arch
cc = 'aarch64-linux-gnu-gcc' if args.arch == 'aarch64' else 'cc'
cxx = 'aarch64-linux-gnu-g++' if args.arch == 'aarch64' else 'c++'
subprocess.run(prefix + [cc, '-std=c11', '-O1', '-g', '-Wall', '-Wextra',
    '-I' + linux(ROOT / 'pinstant-sdk/include'), '-c',
    linux(ROOT / 'graphics/mesa-native/test_vkquake_pipelines.c'), '-o', exe + '.o'], check=True)
if args.arch == 'x86_64':
    extra_libs = ['-lz', '-ldrm']
else:
    drm_dir = str(PurePosixPath(build) / 'subprojects/libdrm-2.4.133')
    extra_libs = [drm_dir + '/libdrm.so', '-Wl,-rpath,' + drm_dir]
subprocess.run(prefix + [cxx, exe + '.o', '-o', exe, '-Wl,--start-group', *inputs,
    '-Wl,--end-group', '-ldl', '-pthread', '-lm', *extra_libs], check=True)
runner = ['qemu-aarch64', '-L', '/usr/aarch64-linux-gnu'] if args.arch == 'aarch64' else []
result = subprocess.run(prefix + ['prlimit', '--core=0', '--', 'timeout', '180', *runner, exe,
    linux(ROOT / 'build/vkquake-engine/generated')], text=True, capture_output=True)
log = ROOT / f'build/vkquake-engine/pipeline-contract-{args.arch}.log'
log.write_text(result.stdout + '\n' + result.stderr)
print(result.stdout)
print(result.stderr[-2500:])
print('Full log:', log)
result.check_returncode()
assert 'vkQuake basic pipelines PASS' in result.stdout
shaders = ['basic.vert', 'basic_alphatest.frag', 'draw_pic_alphatest.frag', 'draw_pic.frag',
           'draw_pic_xbr.vert', 'draw_pic_xbr_alphatest.frag', 'draw_pic_xbr.frag',
           'postprocess.vert', 'mboit_resolve.frag', 'screen_effects_8bit.comp', 'update_lightmap_8bit.comp']
generated = ROOT / 'build/vkquake-engine/generated'
report = {'status': 'PASS', 'scope': __doc__, 'architecture': args.arch,
    'runner': 'qemu-aarch64 Linux' if args.arch == 'aarch64' else 'native Linux',
    'pipelines': 8, 'shader_sha256': {name: hashlib.sha256((generated / (name + '.spv')).read_bytes()).hexdigest()
                                    for name in shaders},
    'shader_adaptations': json.loads((generated / 'shader-adaptations.json').read_text()),
    'driver_build': json.loads((ROOT / f'build/mesa-{args.arch}-native-result.json').read_text()),
    'GPU_execution': False, 'engine_gameplay_acceptance': False}
(ROOT / f'reports/vkquake-pipeline-contract-{args.arch}.json').write_text(json.dumps(report, indent=2) + '\n')
