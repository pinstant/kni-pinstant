"""Generate pinned upstream shaders/embedded resources and native dispatch.

All output stays in build/. SDL and vkQuake submodules remain unmodified.
"""
from pathlib import Path
import ast,hashlib,re,subprocess,sys,concurrent.futures,json,shutil

def generate(root,out,jobs=4):
 source=root/'vendor/vkquake';generated=out/'generated';generated.mkdir(exist_ok=True)
 names=(root/'ports/vkquake/vulkan-imports.txt').read_text().split()
 globals={'vkCreateInstance','vkEnumerateInstanceExtensionProperties'}
 h=['/* Generated native dispatch: direct calls use the SDK static loader. */','#ifndef VQ_ENGINE_VK_H','#define VQ_ENGINE_VK_H','#include <vulkan/vulkan.h>','const char *vq_vk_load_globals(void);','const char *vq_vk_load_instance(VkInstance);']
 c=['#define VQ_VK_IMPLEMENTATION','#include "vq_engine_vk.h"']
 for n in names:h+=['extern PFN_'+n+' vq_'+n+';'];c+=['PFN_'+n+' vq_'+n+';']
 h+=['#ifndef VQ_VK_IMPLEMENTATION']+['#define '+n+' vq_'+n for n in names]+['#endif','#endif']
 for fn,subset,instance in [('globals',[n for n in names if n in globals],'VK_NULL_HANDLE'),('instance',[n for n in names if n not in globals],'instance')]:
  c+=['const char *vq_vk_load_'+fn+'('+('void' if fn=='globals' else 'VkInstance instance')+') {']
  for n in subset:c+=[' vq_'+n+'=(PFN_'+n+')vkGetInstanceProcAddr('+instance+',"'+n+'");',' if(!vq_'+n+')return "'+n+'";']
  c+=[' return 0;','}']
 (generated/'vq_engine_vk.h').write_text('\n'.join(h)+'\n');(generated/'vq_engine_vk.c').write_text('\n'.join(c)+'\n')
 meson=(source/'meson.build').read_text()
 shaders=ast.literal_eval('['+re.search(r'shaders = \[(.*?)\n\]',meson,re.S)[1]+']')
 variants=ast.literal_eval('['+re.search(r'shader_variants = \[(.*?)\n\]',meson,re.S)[1]+']')
 shader_jobs=[(s,Path(s).name,['--target-env','vulkan1.1'] if any(x in s for x in ['sops','ssao_mip','_fp16']) else []) for s in shaders]+[tuple(v) for v in variants]
 # V3D does not advertise sampled-image array dynamic indexing. The upstream
 # four-iteration loop can retain an indirect descriptor lookup after NIR
 # optimization. Keep its arithmetic/early break, but select constant image
 # indices explicitly. Apply only in the isolated build copy, never upstream.
 shader_source=out/'native-shaders'
 shutil.copytree(source/'Shaders',shader_source,dirs_exist_ok=True)
 lightmap=shader_source/'update_lightmap.inc';original=lightmap.read_text()
 lookup='const vec4 sample_tex = texelFetch (lightstyles_textures[i], coords, 0);'
 replacement='''vec4 sample_tex;
			if (i == 0) sample_tex = texelFetch (lightstyles_textures[0], coords, 0);
			else if (i == 1) sample_tex = texelFetch (lightstyles_textures[1], coords, 0);
			else sample_tex = texelFetch (lightstyles_textures[2], coords, 0);'''
 assert original.count(lookup)==1,'Pinned lightmap shader lookup changed'
 adapted=original.replace(lookup,replacement);lightmap.write_text(adapted)
 adaptations=[{'source':'Shaders/update_lightmap.inc','reason':'constant sampled-image indices for V3D without dynamic indexing',
  'original_sha256':hashlib.sha256(original.encode()).hexdigest(),'adapted_sha256':hashlib.sha256(adapted.encode()).hexdigest()}]
 (generated/'shader-adaptations.json').write_text(json.dumps(adaptations,indent=2)+'\n')
 # Host-only upstream tools, using the same pinned sources as Meson.
 prefix=['wsl','-d','Ubuntu','--exec'] if sys.platform=='win32' else []
 def linux(p):return subprocess.check_output(prefix+['wslpath','-u',str(p)],text=True).strip() if prefix else str(p)
 tools={}
 for tool,path in [('bintoc','Shaders/bintoc.c'),('mkpak','Misc/vq_pak/mkpak.c')]:
  exe=generated/tool;tools[tool]=linux(exe)
  subprocess.run(prefix+['cc','-O2',linux(source/path),'-lm','-o',tools[tool]],check=True,capture_output=True)
 # Invoke upstream bintoc in a single host Python process to avoid dozens of
 # WSL startup calls. glslang and spirv-val run through the host PATH.
 def shader(job):
  path,name,flags=job;spv=generated/(name+'.spv');target='vulkan1.1' if '--target-env' in flags else 'vulkan1.0'
  r=subprocess.run(['glslangValidator','-V','--quiet',*flags,str(shader_source/Path(path).name),'-o',str(spv)],capture_output=True,text=True)
  if r.returncode:raise RuntimeError(name+': '+r.stdout+r.stderr)
  subprocess.run(['spirv-val','--target-env',target,str(spv)],check=True,capture_output=True)
  return {'source':path,'name':name,'flags':flags,'target':target,'sha256':hashlib.sha256(spv.read_bytes()).hexdigest()}
 with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:results=list(pool.map(shader,shader_jobs))
 hostgen=linux(generated)
 hostscript='''import subprocess,sys,json
g,bintoc,mkpak,source=sys.argv[1:]
jobs=json.load(open(g+'/shader-jobs.json'))
for j in jobs:
 n=j['name'];subprocess.run([bintoc,g+'/'+n+'.spv',n+'_spv',g+'/'+n+'.c'],check=True)
subprocess.run([mkpak,g+'/vkquake.pak',source+'/Misc/vq_pak',source+'/Misc/vq_pak/vq_pak_contents.txt'],check=True)
subprocess.run([bintoc,'-c',g+'/vkquake.pak','vkquake.pak',g+'/embedded_pak.c'],check=True)
'''
 (generated/'shader-jobs.json').write_text(json.dumps(results,indent=2)+'\n')
 subprocess.run(prefix+['python3','-c',hostscript,hostgen,tools['bintoc'],tools['mkpak'],linux(source)],check=True,capture_output=True)
 return [generated/'vq_engine_vk.c',generated/'embedded_pak.c',*[generated/(j['name']+'.c') for j in results]],results
