"""Retain pinned Mesa/Khronos notices with the optional binary SDK component."""
from pathlib import Path
import re
ROOT=Path(__file__).resolve().parents[1];source=ROOT/'vendor/mesa'
parts=[(source/'docs/license.rst').read_text()]
for name in ['MIT','Apache-2.0','BSL-1.0','SGI-B-2.0']:
    parts+=['\n'+name+'\n'+'='*len(name)+'\n',(source/'licenses'/name).read_text()]
seen=set()
for directory in ['src/broadcom','src/compiler','src/vulkan','src/util','src/c11','include/vulkan','include/vk_video']:
    for path in sorted((source/directory).rglob('*')):
        if path.suffix not in ['.c','.h','.cpp','.hpp']:continue
        for block in re.findall(r'/\*.*?\*/',path.read_text(errors='replace')[:8000],flags=re.S):
            if ('Copyright' in block or 'SPDX-License-Identifier' in block) and block not in seen:
                seen.add(block);parts+=['\n'+path.relative_to(source).as_posix()+'\n',block+'\n']
target=ROOT/'pinstant-sdk/runtime/libpinvulkan/MESA-LICENSE.rst'
target.write_text('\n'.join(parts))
