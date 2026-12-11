"""Validate SPIR-V and run a headless render-to-texture fixture on the HOST GPU."""
from pathlib import Path
import os,subprocess,sys,json
ROOT=Path(__file__).resolve().parents[1];OUT=ROOT/'build/vulkan';OUT.mkdir(exist_ok=True)
def run(args):
    result=subprocess.run([str(x) for x in args],cwd=ROOT,capture_output=True,text=True)
    if result.returncode:
        print(result.stdout);print(result.stderr,file=sys.stderr);result.check_returncode()
    return result
for stage in ['vert','frag']:
    print(run(['glslangValidator','-V','--target-env','vulkan1.0',f'graphics/shaders/triangle.{stage}','-o',OUT/f'triangle.{stage}.spv']).stdout.strip())
    run(['spirv-val','--target-env','vulkan1.0',OUT/f'triangle.{stage}.spv'])
if sys.platform=='win32':
    sdk=Path(os.environ.get('VULKAN_SDK','C:/VulkanSDK/1.4.357.0'))
    args=['clang','-std=c11','-O2','-Wall','-Wextra','-D_CRT_SECURE_NO_WARNINGS','-I',sdk/'Include','graphics/host/offscreen.c',sdk/'Lib/vulkan-1.lib','-o',OUT/'offscreen.exe']
    exe=OUT/'offscreen.exe'
else:
    args=['clang','-std=c11','-O2','-Wall','-Wextra','graphics/host/offscreen.c','-lvulkan','-o',OUT/'offscreen']
    exe=OUT/'offscreen'
compiled=run(args)
if compiled.stderr:print(compiled.stderr)
result=run([exe]);print(result.stdout.strip())
if result.stderr:print(result.stderr)
from PIL import Image
Image.open(OUT/'offscreen.ppm').save(OUT/'offscreen.png')
report={'scope':'HOST ONLY, not Pinstant driver validation','shader_target':'Vulkan 1.0 / SPIR-V 1.0','result':result.stdout.strip(),'image':'build/vulkan/offscreen.png'}
(OUT/'result.json').write_text(json.dumps(report,indent=2)+'\n')
