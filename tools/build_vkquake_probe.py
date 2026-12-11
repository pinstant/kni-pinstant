"""Build vkQuake's unmodified water shader and the native platform bring-up."""
from pathlib import Path
import argparse, subprocess, struct, re, sys, hashlib, json
ROOT=Path(__file__).resolve().parents[1]; project=ROOT/'games/vkquake-platform';out=ROOT/'build/vkquake';out.mkdir(parents=True,exist_ok=True)
p=argparse.ArgumentParser();p.add_argument('--prepare-only',action='store_true');a=p.parse_args()
pin='c7ed7272dd230175383b8870f9a6ef856febd903';vendor=ROOT/'vendor/vkquake'
assert subprocess.check_output(['git','-C',str(vendor),'rev-parse','HEAD'],text=True).strip()==pin
assert not subprocess.check_output(['git','-C',str(vendor),'status','--porcelain'],text=True).strip()
shader=vendor/'Shaders/cs_tex_warp.comp';spv=out/'warp.spv'
subprocess.run(['glslangValidator','-V','--target-env','vulkan1.0',str(shader),'-o',str(spv)],check=True)
subprocess.run(['spirv-val','--target-env','vulkan1.0',str(spv)],check=True)
data=spv.read_bytes();words=struct.unpack('<'+'I'*(len(data)//4),data)
(project/'src/warp_shader.h').write_text('/* Generated from pinned GPL-2.0-or-later vkQuake shader. */\n#include <stdint.h>\nstatic const uint32_t warp_spv[]={\n'+'\n'.join(','.join(hex(v) for v in words[i:i+8])+',' for i in range(0,len(words),8))+'\n};\n')
commands=sorted(set(re.findall(r'\b(vk[A-Z]\w+)\s*\(',(project/'src/probe.c').read_text())))
header=['/* Generated GPL-2.0-or-later dispatch. */','#ifndef VQ_VK_H','#define VQ_VK_H','#define VK_NO_PROTOTYPES','#include <vulkan/vulkan_core.h>','void vq_vk_load(VkInstance);'];impl=['/* Generated GPL-2.0-or-later dispatch. */','#include "vq.h"']
for name in commands:header += [f'extern PFN_{name} vq_{name};',f'#define {name} vq_{name}'];impl.append(f'PFN_{name} vq_{name};')
impl.append('void vq_vk_load(VkInstance i){')
for name in commands:impl.append(f'vq_{name}=(PFN_{name})vq_resolve(i,"{name}");')
impl.append('}');header.append('#endif')
(project/'src/vq_vk.h').write_text('\n'.join(header)+'\n');(project/'src/vq_vk.c').write_text('\n'.join(impl)+'\n')
(project/'SOURCE.json').write_text(json.dumps({'repository':'https://github.com/Novum/vkQuake','commit':pin,'upstream_version':'1.37','shader':'Shaders/cs_tex_warp.comp','shader_sha256':hashlib.sha256(shader.read_bytes()).hexdigest(),'SPIRV_sha256':hashlib.sha256(data).hexdigest(),'source_modified':False,'scope':'renderer bring-up; not the complete vkQuake game'},indent=2)+'\n')
if not a.prepare_only:
 for command in ['build','package']:subprocess.run([sys.executable,str(ROOT/'pinstant-sdk/tools/pin.py'),command,str(project)],check=True)
