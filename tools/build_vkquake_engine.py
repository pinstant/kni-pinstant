"""Cross-compile pinned vkQuake engine objects against native SDK headers.

This is the full engine integration worktree, separate from the shader probe.
Upstream submodules remain untouched. Compilation failures are retained as a
concrete platform work list; this script does not substitute dummy engine code.
"""
from pathlib import Path
import argparse,subprocess,sys,json,re,tarfile,hashlib,concurrent.futures,runpy
from vkquake_assets import generate
ROOT=Path(__file__).resolve().parents[1];upstream=ROOT/'vendor/vkquake'
ap=argparse.ArgumentParser();ap.add_argument('--jobs',type=int,default=4)
# A test build passes its own folder and report so the measured build, its
# object cache and its report stay exactly as they are.
ap.add_argument('--out',default='build/vkquake-engine');ap.add_argument('--report',default='reports/vkquake-engine-build.json');a=ap.parse_args()
out=ROOT/a.out;out.mkdir(parents=True,exist_ok=True);report_path=ROOT/a.report
sdk_tools=runpy.run_path(str(ROOT/'pinstant-sdk/tools/pin.py'))
sdk_tools['build_sdk_libs'](sdk_tools['Toolchain']())
native_sdk=json.loads((ROOT/'reports/native-vulkan-sdk.json').read_text())
assert native_sdk.get('adapter_sources_sha256'),'Rebuild the native SDK library with tools/link_native_mesa.py --library'
for name,digest in native_sdk['adapter_sources_sha256'].items():
 assert hashlib.sha256((ROOT/name).read_bytes()).hexdigest()==digest,'Stale native SDK adapter: '+name+'; rebuild tools/link_native_mesa.py --library'
assert hashlib.sha256((ROOT/'pinstant-sdk/lib/aarch64/libpinvulkan.a').read_bytes()).hexdigest()==native_sdk['library_sha256'],'Native SDK archive does not match its report'
pin=subprocess.check_output(['git','-C',str(upstream),'rev-parse','HEAD'],text=True).strip()
assert pin=='c7ed7272dd230175383b8870f9a6ef856febd903'
source=out/'source';marker=out/'source-pin'
archive=out/'engine-source.tar'
if not marker.exists() or marker.read_text()!=pin or not archive.exists():
 subprocess.run(['git','-C',str(upstream),'archive','--format=tar','--output='+str(archive),'HEAD','Quake','Shaders','Misc'],check=True)
 marker.write_text(pin)
# Cached adaptations from another branch must never become build inputs.
source.mkdir(exist_ok=True)
with tarfile.open(archive) as tar:tar.extractall(source,filter='data')
# Apply native integration only to the extracted tree, always from pinned text.
def adapt(name,replacements):
 text=subprocess.check_output(['git','-C',str(upstream),'show','HEAD:'+name],text=True)
 for old,new in replacements:
  assert text.count(old)==1,(name,old,text.count(old));text=text.replace(old,new)
 (source/name).write_text(text)
adapt('Quake/core/arch_def.h',[('#if defined(_WIN64)','#if defined(PINSTANT_NATIVE)\n#define PLATFORM_STRING "Pinstant"\n#elif defined(_WIN64)')])
adapt('Quake/net/sys.h',[('#define __NET_SYS_H__','#define __NET_SYS_H__\n#if defined(PINSTANT_NATIVE)\ntypedef int sys_socket_t;\n#define INVALID_SOCKET (-1)\n#define SOCKET_ERROR (-1)\n#define AF_INET 2\n#define AF_INET6 10\nstruct in_addr { unsigned int s_addr; };\nstruct sockaddr_in { unsigned short sin_family,sin_port; struct in_addr sin_addr; unsigned char padding[8]; };\nstruct sockaddr_in6 { unsigned short sin6_family,sin6_port; unsigned int flow; unsigned char sin6_addr[16]; unsigned int scope; };\n#endif')])
adapt('Quake/core/mem.c',[('#ifndef _WIN32\n#include <pthread.h>','#if !defined(_WIN32) && !defined(PINSTANT_NATIVE)\n#include <pthread.h>'),('#ifdef _WIN32\n\tmax_thread_stack_alloc_size = MAX_STACK_ALLOC_SIZE;','#if defined(PINSTANT_NATIVE)\n\tmax_thread_stack_alloc_size = 64 * 1024;\n#elif defined(_WIN32)\n\tmax_thread_stack_alloc_size = MAX_STACK_ALLOC_SIZE;')])
adapt('Quake/renderer/video_sdl.c',[('vid_fsaa = {"vid_fsaa", "4", CVAR_ARCHIVE}', 'vid_fsaa = {"vid_fsaa", "0", CVAR_ARCHIVE}'),('\tputenv (vid_center); /* SDL_putenv is problematic in versions <= 1.2.9 */','#if !defined(PINSTANT_NATIVE)\n\tputenv (vid_center); /* SDL_putenv is problematic in versions <= 1.2.9 */\n#endif'),('if (err != VK_SUCCESS)\n\t\tSys_Error ("Couldn\'t create Vulkan instance with code %i", (int)err);','if (err != VK_SUCCESS)\n\t\tSys_Error ("Couldn\'t create Vulkan instance with code %i", (int)err);\n\tconst char *missing_native_proc = vq_vk_load_instance(vulkan_instance);\n\tif(missing_native_proc) Sys_Error("Native Vulkan entry missing: %s",missing_native_proc);')])
adapt('Quake/renderer/targets.h',[('#include <vulkan/vulkan.h>','#include <vulkan/vulkan.h>\n#include "vq_engine_vk.h"')])
adapt('Quake/renderer/texmgr.c',[('#define TEXTURE_HEAP_MEMORY_SIZE_MB 64','#define TEXTURE_HEAP_MEMORY_SIZE_MB 16 /* Smaller growing segments for the native BO pool. */')])
adapt('Quake/renderer/mesh.c',[('#define MESH_HEAP_SIZE_MB\t16','#define MESH_HEAP_SIZE_MB\t4 /* Grow as needed without desktop-size reservations. */')])
adapt('Quake/renderer/misc.c',[
 ('VkResult err = vkAllocateMemory (vulkan_globals.device, memory_allocate_info, NULL, &memory->handle);\n\t\tif (err != VK_SUCCESS)\n\t\t\tSys_Error ("vkAllocateMemory failed with code %i", (int)err);',
  'VkResult err = vkAllocateMemory (vulkan_globals.device, memory_allocate_info, NULL, &memory->handle);\n\t\tif (err != VK_SUCCESS)\n\t\t\tSys_Error ("vkAllocateMemory failed: %llu bytes, device %llu host %llu bytes, code %i", (unsigned long long)memory_allocate_info->allocationSize, (unsigned long long)Atomic_LoadUInt64(&total_device_vulkan_allocation_size), (unsigned long long)Atomic_LoadUInt64(&total_host_vulkan_allocation_size), (int)err);')])
adapt('Quake/quakedef.h',[('#include "quakever.h"','#include "quakever.h"\n#include "vq_engine_vk.h"\n#include "vq_profile.h"')])
pipeline_text=subprocess.check_output(['git','-C',str(upstream),'show','HEAD:Quake/renderer/pipeline.c'],text=True)
body=re.search(r'void R_CreatePipelines \(\)\n\{(.*?)\n\}',pipeline_text,re.S)[0]
steps=re.findall(r'\t(R_(?:Create\w+Pipelines|InitVertexAttributes)) \(\);',body)
changed=body
for i,step in enumerate(steps):
 label=re.sub(r'([A-Z]+)([A-Z][a-z])',r'\1 \2',re.sub(r'([a-z0-9])([A-Z])',r'\1 \2',step.removeprefix('R_Create').removeprefix('R_Init')))
 changed=changed.replace('\t'+step+' ();',f'\tif(vq_pipeline_progress("{label}",{int((i+1)*1000/(len(steps)+1))})) goto native_shader_cleanup;\n\t{step} ();')
changed=changed.replace('\tR_DestroyShaderModules ();','native_shader_cleanup:\n\tR_DestroyShaderModules ();')
adapt('Quake/renderer/pipeline.c',[(body,changed),('#include "quakedef.h"','#include "quakedef.h"\n#include "vq_native_loading.h"'),('Con_Warning ("Disabling SSAO due to pipeline creation failure\\n");','Sys_Printf ("Disabling SSAO due to pipeline creation failure\\n");'),
 ('\tconst VkResult err = vkCreateGraphicsPipelines (vulkan_globals.device, VK_NULL_HANDLE, 1, &infos->graphics_pipeline, NULL, &pipeline->handle);',
  '\tSys_Printf("Compiling graphics pipeline %s (subpass %u)\\n", name, infos->graphics_pipeline.subpass);\n\tconst VkResult err = vkCreateGraphicsPipelines (vulkan_globals.device, VK_NULL_HANDLE, 1, &infos->graphics_pipeline, NULL, &pipeline->handle);'),
 ('\tconst VkResult err = vkCreateComputePipelines (vulkan_globals.device, VK_NULL_HANDLE, 1, &create_info, NULL, &pipeline->handle);',
  '\tSys_Printf("Compiling compute pipeline %s\\n", name);\n\tconst VkResult err = vkCreateComputePipelines (vulkan_globals.device, VK_NULL_HANDLE, 1, &create_info, NULL, &pipeline->handle);')])
video=source/'Quake/renderer/video_sdl.c'
text=video.read_text().replace('#include "quakedef.h"','#include "quakedef.h"\n#include "vq_native_loading.h"')
assert text.count('\tR_CreatePipelines ();')==1
video.write_text(text.replace('\tR_CreatePipelines ();','\tif(vq_create_pipelines()) { render_resources_created = true; Sys_Quit(); }'))
text=video.read_text()
needle='device_features.independentBlend = independent_blend;'
assert text.count(needle)==1
text=text.replace(needle,needle+'\n\tif(!independent_blend) Sys_Error("Native vkQuake requires independent MRT blending for its pipeline set");\n\tSys_Printf("Native independentBlend enabled for MRT pipelines\\n");')
video.write_text(text.replace('if(missing_native_proc) Sys_Error("Native Vulkan entry missing: %s",missing_native_proc);','if(missing_native_proc) Sys_Error("Native Vulkan entry missing: %s",missing_native_proc);\n\tvq_profile_install();'))
adapt('Quake/renderer/swapchain.c',[
 ('swapchain_create_info.minImageCount = q_max ((vsync >= 2) ? 3 : 2, vulkan_surface_capabilities.minImageCount);',
  'swapchain_create_info.minImageCount = q_max (3, vulkan_surface_capabilities.minImageCount); /* Native FIFO: retain a scanout while two frames can progress. */'),
 ('fpGetSwapchainImagesKHR (vulkan_globals.device, vulkan_swapchain, &num_swap_chain_images, swapchain_images);',
  'fpGetSwapchainImagesKHR (vulkan_globals.device, vulkan_swapchain, &num_swap_chain_images, swapchain_images);\n\tSys_Printf("Native FIFO scanout images: %u\\n", num_swap_chain_images);'),
 ('\tVkResult err =\n\t\tfpAcquireNextImageKHR', '\tuint64_t profile_acquire=vq_profile_clock();\n\tVkResult err =\n\t\tfpAcquireNextImageKHR'),
 ('VK_NULL_HANDLE, &frame->index);','VK_NULL_HANDLE, &frame->index);\n\tvq_profile_add(VQ_ACQUIRE,profile_acquire);'),
 ('\terr = fpQueuePresentKHR (vulkan_globals.queue, &present_info);','\tuint64_t profile_present=vq_profile_clock();\n\terr = fpQueuePresentKHR (vulkan_globals.queue, &present_info);\n\tvq_profile_add(VQ_PRESENT,profile_present);')])
assert 'minImageCount = q_max (3,' in (source/'Quake/renderer/swapchain.c').read_text(), 'Final native swapchain must request three images'
adapt('Quake/host/host.c',[
 ('\tif (host_speeds.value)\n\t\ttime3 = Sys_DoubleTime ();','\tuint64_t profile_stage=vq_profile_clock();\n\tif (host_speeds.value)\n\t\ttime3 = Sys_DoubleTime ();'),
 ('\tSCR_UpdateScreen (true);','\tvq_profile_add(VQ_SIMULATION,profile_stage);\n\tprofile_stage=vq_profile_clock();\n\tSCR_UpdateScreen (true);'),
 ('\t// update audio','\tvq_profile_add(VQ_GRAPHICS,profile_stage);\n\tprofile_stage=vq_profile_clock();\n\t// update audio'),
 ('\thost_framecount++;','\tvq_profile_add(VQ_SOUND,profile_stage);\n\tvq_profile_frame();\n\thost_framecount++;')])
adapt('Quake/platform/main.c',[('#include "quakedef.h"','#include "quakedef.h"\n#include "vq_native_sdl.h"'),('\tHost_Init ();','\tHost_Init ();\n\tif(vq_start_workers()) Sys_Error("Native engine workers could not start");')])
adapt('Quake/core/tasks.c',[('uint32_t task_index = TaskQueuePop (executable_task_queue);','uint32_t task_index = TaskQueuePop (executable_task_queue);\n\t\tif(task_index == UINT32_MAX) return 0;'),('num_workers = CLAMP (1, SDL_GetNumLogicalCPUCores (), TASKS_MAX_WORKERS);','num_workers = 1; /* Main + engine task worker + Mesa queue use three application cores. */')])
with (source/'Quake/core/tasks.c').open('a') as f:f.write('\n/* Native lifecycle sentinel: caller has stopped frame submission. */\nvoid vq_stop_tasks(void) { for(int i=0;i<num_workers;i++) TaskQueuePush(executable_task_queue,UINT32_MAX); }\n')
adapt('Quake/platform/steam.c',[('#ifdef _WIN32\n\tif (_putenv_s ("SteamAppId", appid) != 0)','#if defined(PINSTANT_NATIVE)\n\treturn false; /* Native content is managed by Pinstant. */\n#elif defined(_WIN32)\n\tif (_putenv_s ("SteamAppId", appid) != 0)')])
resource=subprocess.check_output(['clang','-print-resource-dir'],text=True).strip()
flags=['--target=aarch64-none-elf','-mcpu=cortex-a72','-mno-outline-atomics','-std=gnu11','-O2','-fPIE','-fvisibility=hidden','-ffunction-sections','-fdata-sections','-ffreestanding','-fno-math-errno','-nostdinc','-isystem',resource+'/include','-isystem',str(ROOT/'pinstant-sdk/runtime/libc/include'),'-I'+str(ROOT/'pinstant-sdk/include'),'-I'+str(ROOT/'ports/vkquake/include'),'-I'+str(ROOT/'vendor/sdl2/include'),'-I'+str(source/'Quake'),'-DPINSTANT_NATIVE=1','-DUSE_CRT_MALLOC=1','-DTASK_AFFINITY_NOT_AVAILABLE=1','-Wno-trigraphs']
flags+=['-femulated-tls','-include','alloca.h','-Werror=implicit-function-declaration']
flags+=['-I'+str(ROOT/'graphics/mesa-native')]
assets,shader_results=generate(ROOT,out,a.jobs)
flags+=['-I'+str(out/'generated')]
meson=(upstream/'meson.build').read_text();block=re.search(r'srcs = \[(.*?)\n\]',meson,re.S)[1]
files=re.findall(r"'(Quake/[^']+\.c)'",block)
files.remove('Quake/content/addons.c');files.append('ports/vkquake/src/addons_store.c')
files += ['ports/vkquake/src/'+name+'.c' for name in ['tls','main_call','stdio','sdl_threads','sdl_platform','system','network','entry','loading','profile']]
files += [p.relative_to(ROOT).as_posix() for p in assets]
header_hash=hashlib.sha256()
for folder in [ROOT/'pinstant-sdk/include',ROOT/'pinstant-sdk/runtime/libc/include',ROOT/'ports/vkquake/include',ROOT/'vendor/sdl2/include',source/'Quake',out/'generated']:
 for p in sorted(folder.rglob('*.h')):
  header_hash.update(p.relative_to(ROOT).as_posix().encode());header_hash.update(p.read_bytes())
for p in sorted((source/'Quake/third_party').glob('*.c')):header_hash.update(p.read_bytes())
header_key=header_hash.hexdigest()
old_report=report_path
cached={r['source']:r for r in json.loads(old_report.read_text()).get('objects',[])} if old_report.exists() else {}
def compile(name):
 path=(source if name.startswith('Quake/') else ROOT)/name;obj=out/'obj'/(name.replace('/','_')+'.o');obj.parent.mkdir(exist_ok=True)
 extra=['-include',str(ROOT/'ports/vkquake/include/vq_native_stdio.h')] if name.startswith('Quake/') else []
 if name=='Quake/platform/main.c':extra+=['-Dmain=vq_game_main']
 key=hashlib.sha256(path.read_bytes()+json.dumps([flags,extra,header_key]).encode()).hexdigest()
 prior=cached.get(name,{})
 if obj.exists() and prior.get('build_key')==key and prior.get('compiled'):return {**prior,'reused':True}
 r=subprocess.run(['clang',*flags,*extra,'-c',str(path),'-o',str(obj)],text=True,capture_output=True)
 log=r.stdout+r.stderr;(out/'obj'/(name.replace('/','_')+'.log')).write_text(log)
 return {'source':name,'compiled':r.returncode==0,'errors':re.findall(r'^.*(?:fatal error|error):.*$',log,re.M),'build_key':key,'reused':False}
with concurrent.futures.ThreadPoolExecutor(max_workers=a.jobs) as pool:results=list(pool.map(compile,files))
report={'scope':__doc__,'upstream_commit':pin,'SDL_header_commit':subprocess.check_output(['git','-C',str(ROOT/'vendor/sdl2'),'rev-parse','HEAD'],text=True).strip(),'target':'aarch64-none-elf / cortex-a72','compiled':sum(r['compiled'] for r in results),'total':len(results),'objects':results,'linked':False,'playable':False}
report['shader_jobs']=shader_results
report['shader_adaptations']=json.loads((out/'generated/shader-adaptations.json').read_text())
report['SDK_commit']=subprocess.check_output(['git','-C',str(ROOT/'pinstant-sdk'),'rev-parse','HEAD'],text=True).strip()
report['native_driver_library_sha256']=native_sdk['library_sha256']
if report['compiled']==len(results):
 note=out/'pin_note.o'
 subprocess.run(['clang',*flags,'-DPIN_STACK_SIZE=2097152','-c',str(ROOT/'pinstant-sdk/runtime/libpin/pin_note.c'),'-o',str(note)],check=True)
 objects=[str(out/'obj'/(name.replace('/','_')+'.o')) for name in files]
 elf=out/'game.elf';sdk=ROOT/'pinstant-sdk'
 link=[sdk_tools['find_tool']('ld.lld'),'-pie','--no-dynamic-linker','-z','max-page-size=4096','-z','norelro','--pack-dyn-relocs=none','--gc-sections','--hash-style=sysv','-nostdlib','-T',str(sdk/'ldscripts/pinstant.ld'),'-e','_pin_start','-Map',str(out/'game.map'),'-o',str(elf),*objects,str(note),'--start-group',*[str(sdk/'lib/aarch64'/('lib'+n+'.a')) for n in ['pinvulkan','pinthread','pin','c','m']],'--end-group']
 (out/'link-command.json').write_text(json.dumps(link,indent=2)+'\n')
 r=subprocess.run(link,text=True,capture_output=True)
 (out/'link.log').write_text(r.stdout+r.stderr)
 report['linked']=r.returncode==0
 report['link_errors']=(r.stdout+r.stderr).splitlines()
 if report['linked']:
  check=subprocess.run([sys.executable,str(sdk/'tools/pin.py'),'check',str(elf)],text=True,capture_output=True)
  report['SDK_ELF_check']=check.returncode==0;report['SDK_ELF_output']=check.stdout+check.stderr
  report['ELF_sha256']=hashlib.sha256(elf.read_bytes()).hexdigest()
 print('Native engine link:',report['linked'])
 if not report['linked']:print((r.stdout+r.stderr)[:6000])
report_path.write_text(json.dumps(report,indent=2)+'\n')
print('Native vkQuake objects:',report['compiled'],'/',len(results))
unique=sorted(set(error.split('error:',1)[-1].strip() for r in results for error in r['errors']))
for error in unique[:24]:print(error)
sys.exit(0 if report['compiled']==len(results) and report['linked'] and report.get('SDK_ELF_check') else 1)
