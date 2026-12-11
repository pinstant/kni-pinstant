"""Inventory the pinned vkQuake baseline and its native platform work."""
from pathlib import Path
import subprocess,json,re
ROOT=Path(__file__).resolve().parents[1];source=ROOT/'vendor/vkquake';out=ROOT/'build/vkquake/audit';out.mkdir(parents=True,exist_ok=True)
pin=subprocess.check_output(['git','-C',str(source),'rev-parse','HEAD'],text=True).strip()
files=list((source/'Quake').rglob('*.c'))
texts={p.relative_to(source).as_posix():p.read_text(errors='replace') for p in files if 'third_party' not in p.parts}
symbols=lambda prefix:sorted(set(name for text in texts.values() for name in re.findall(r'\b('+prefix+r'\w+)\s*\(',text)))
meson=(source/'meson.build').read_text();base=re.search(r'shaders = \[(.*?)\n\]',meson,re.S)[1]
shaders=re.findall(r"'(Shaders/[^']+)'",base)
results=[]
optional_prefixes=('ray_debug','ssao_','skinning','mesh_interpolate')
for name in shaders:
    if Path(name).name.startswith(optional_prefixes):continue
    spv=out/(Path(name).name+'.spv')
    run=subprocess.run(['glslangValidator','-V','--target-env','vulkan1.0',str(source/name),'-o',str(spv)],text=True,capture_output=True)
    validated=False
    if not run.returncode:
        val=subprocess.run(['spirv-val','--target-env','vulkan1.0',str(spv)],text=True,capture_output=True);validated=not val.returncode
    results.append({'source':name,'compiled':run.returncode==0,'SPIRV_validated':validated,'error':run.stdout[-1200:] if run.returncode else None})
report={'scope':__doc__,'upstream':{'repository':'https://github.com/Novum/vkQuake','commit':pin,'modified':False},
 'Vulkan_API':'upstream explicitly falls back to Vulkan 1.0','Vulkan_header_required':'1.4.341','SDK_header':int(re.search(r'#define VK_HEADER_VERSION\s+(\d+)',(ROOT/'pinstant-sdk/include/vulkan/vulkan_core.h').read_text())[1]),
 'renderer_symbols':symbols('vk'),'SDL_symbols_raw_conditional_inventory':symbols('SDL_'),
 'inventory_note':'raw source inventory includes SDL2/SDL3 and optional feature branches; it is not a list of mandatory imports',
 'baseline_shader_compilation':results,
 'required_render_paths':['graphics+compute queue','RGBA8 sampled/color/storage image support','D24S8 or D32S8 depth/stencil','BGRA swapchain COLOR_ATTACHMENT + TRANSFER_SRC','indexed indirect draws','secondary command buffers','dynamic uniform/storage buffers','sampled texture upload and mip generation'],
 'implemented_bringup':['unmodified water shader','sampled texture/storage image dispatch','shader-write to transfer readback','linear GPU blit/presentation','depth-stencil renderpass clear','swapchain screenshot readback'],
 'native_driver_fixes':['advertise/accept transfer-source swapchain images','timestampComputeAndGraphics false, matching zero timestampValidBits'],
 'platform_work':[
  {'area':'SDL window/input/audio','state':'native adapter required; no SDL runtime in SDK'},
  {'area':'task pool','state':'bound one engine worker plus one Mesa queue worker; defer task workers during loading setup and join at exit'},
  {'area':'filesystem','state':'replace Unix userdirs, dirent and FILE identity; marshal worker filesystem calls to OS main'},
  {'area':'allocator/stack','state':'USE_CRT_MALLOC; replace pthread stack introspection with known SDK stack bounds'},
  {'area':'desktop services','state':'replace or explicitly disable Steam, curl addons, desktop dialogs and extra codecs for initial native build'},
  {'area':'save lifecycle','state':'map configuration/saves into SDK save namespace; suspend none until serializer exists'},
  {'area':'game data','state':'use existing authorized/local data for private testing; no game data bundled'},
  {'area':'renderer coverage','state':'full engine initialization/frame still required; shader bring-up is not full renderer acceptance'}],
 'complete_game_port':False}
(ROOT/'reports/vkquake-audit.json').write_text(json.dumps(report,indent=2)+'\n')
print('vkQuake source',pin,'baseline shaders',sum(r['SPIRV_validated'] for r in results),'/',len(results))
for r in results:
 if not r['SPIRV_validated']:print('Shader needs work:',r['source'],r['error'])
