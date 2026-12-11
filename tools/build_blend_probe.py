"""Generate deterministic MRT shaders/dispatch and package the private probe."""
from pathlib import Path
import argparse,hashlib,json,re,shutil,struct,subprocess,sys
ROOT=Path(__file__).resolve().parents[1];p=ROOT/'games/vulkan-blend-probe';out=ROOT/'build/blend';out.mkdir(parents=True,exist_ok=True)
ap=argparse.ArgumentParser();ap.add_argument('--prepare-only',action='store_true');a=ap.parse_args()
header=['/* Generated SPIR-V. MIT */','#include <stdint.h>'];hashes={}
for stage,name in [('vert','fullscreen.vert'),('frag','mrt.frag')]:
 spv=out/(stage+'.spv');subprocess.run(['glslangValidator','-V','--target-env','vulkan1.0',str(p/'shaders'/name),'-o',str(spv)],check=True);subprocess.run(['spirv-val','--target-env','vulkan1.0',str(spv)],check=True)
 data=spv.read_bytes();words=struct.unpack('<'+'I'*(len(data)//4),data);hashes[stage]=hashlib.sha256(data).hexdigest()
 header+=['static const uint32_t blend_'+stage+'_spv[]={',* [','.join(hex(v) for v in words[i:i+8])+',' for i in range(0,len(words),8)],'};']
(p/'src/blend_shaders.h').write_text('\n'.join(header)+'\n')
names=sorted(set(re.findall(r'\b(vk[A-Z]\w+)\s*\(',(p/'src/probe.c').read_text())))
h=['/* Generated dispatch. MIT */','#ifndef BLEND_VK_H','#define BLEND_VK_H','#include "probe.h"','void blend_vk_load(VkInstance);'];c=['/* Generated dispatch. MIT */','#include "probe.h"']
for n in names:h += [f'extern PFN_{n} blend_{n};',f'#define {n} blend_{n}'];c += [f'PFN_{n} blend_{n};']
c += ['void blend_vk_load(VkInstance instance){']+[f'blend_{n}=(PFN_{n})blend_resolve(instance,"{n}");' for n in names]+['}'];h+=['#endif']
(p/'src/blend_vk.h').write_text('\n'.join(h)+'\n');(p/'src/blend_vk.c').write_text('\n'.join(c)+'\n')
(out/'shaders.json').write_text(json.dumps(hashes,indent=2)+'\n')
shutil.copytree(ROOT/'games/vulkan-compute-probe/media',p/'media',dirs_exist_ok=True);shutil.copy2(ROOT/'games/vulkan-compute-probe/LICENSE',p/'LICENSE')
if not a.prepare_only:
 for cmd in ['build','package']:subprocess.run([sys.executable,str(ROOT/'pinstant-sdk/tools/pin.py'),cmd,str(p)],check=True)
