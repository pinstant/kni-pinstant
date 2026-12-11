"""Compile the shared-memory compute test and its ordinary Vulkan dispatch."""
from pathlib import Path
import argparse,re,struct,subprocess,sys
ROOT=Path(__file__).resolve().parents[1];project=ROOT/'games/vulkan-compute-probe';out=ROOT/'build/compute';out.mkdir(parents=True,exist_ok=True)
p=argparse.ArgumentParser();p.add_argument('--prepare-only',action='store_true');a=p.parse_args()
spv=out/'check.spv';subprocess.run(['glslangValidator','-V','--target-env','vulkan1.0',str(project/'shaders/check.comp'),'-o',str(spv)],check=True);subprocess.run(['spirv-val','--target-env','vulkan1.0',str(spv)],check=True)
data=spv.read_bytes();words=struct.unpack('<'+'I'*(len(data)//4),data)
(project/'src/compute_shader.h').write_text('/* Generated compute shader. MIT */\n#include <stdint.h>\nstatic const uint32_t compute_spv[]={\n'+'\n'.join(','.join(hex(v) for v in words[i:i+8])+',' for i in range(0,len(words),8))+'\n};\n')
commands=sorted(set(re.findall(r'\b(vk[A-Z]\w+)\s*\(',(project/'src/probe.c').read_text())))
header=['/* Generated Vulkan dispatch. MIT */','#ifndef COMPUTE_VK_H','#define COMPUTE_VK_H','#define VK_NO_PROTOTYPES','#include <vulkan/vulkan_core.h>','void compute_vk_load(VkInstance);'];impl=['/* Generated Vulkan dispatch. MIT */','#include "probe.h"']
for name in commands:header.extend([f'extern PFN_{name} compute_{name};',f'#define {name} compute_{name}']);impl.append(f'PFN_{name} compute_{name};')
impl.append('void compute_vk_load(VkInstance instance){')
for name in commands:impl.append(f'compute_{name}=(PFN_{name})compute_resolve(instance,"{name}");')
impl.append('}');header.append('#endif');(project/'src/compute_vk.h').write_text('\n'.join(header)+'\n');(project/'src/compute_vk.c').write_text('\n'.join(impl)+'\n')
if not a.prepare_only:
    for cmd in ['build','package']:subprocess.run([sys.executable,str(ROOT/'pinstant-sdk/tools/pin.py'),cmd,str(project)],check=True)
