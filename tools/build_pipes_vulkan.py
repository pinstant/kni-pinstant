"""Compile/validate the checked-in Pipes shaders and build its regular SDK app."""
from pathlib import Path
import subprocess,sys,struct,argparse
ROOT=Path(__file__).resolve().parents[1]
parser=argparse.ArgumentParser();parser.add_argument('--shaders-only',action='store_true');args=parser.parse_args()
project=ROOT/'pinstant-sdk/apps/screensavers/pipes-vulkan'
out=ROOT/'build/pipes-vulkan';out.mkdir(parents=True,exist_ok=True)
words=[]
for stage in ['vert','frag']:
    spv=out/f'pipes.{stage}.spv'
    subprocess.run(['glslangValidator','-V','--target-env','vulkan1.0',str(project/f'shaders/pipes.{stage}'),'-o',str(spv)],check=True)
    subprocess.run(['spirv-val','--target-env','vulkan1.0',str(spv)],check=True)
    data=spv.read_bytes();values=struct.unpack('<'+'I'*(len(data)//4),data)
    words.append('static const uint32_t pipes_'+stage+'_spv[] = {\n'+
        '\n'.join(','.join(hex(n) for n in values[i:i+8])+',' for i in range(0,len(values),8))+'\n};')
(project/'src/pipes_shaders.h').write_text('/* Generated from shaders/pipes.* by glslangValidator. SPDX-License-Identifier: MIT */\n'+'\n'.join(words)+'\n')
if not args.shaders_only:
    subprocess.run([sys.executable,str(ROOT/'pinstant-sdk/tools/pin.py'),'build',str(project)],check=True)
    subprocess.run([sys.executable,str(ROOT/'pinstant-sdk/tools/pin.py'),'package',str(project)],check=True)
