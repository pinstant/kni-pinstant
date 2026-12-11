"""Publish a compact, checked report from a completed native Pipes acceptance."""
from pathlib import Path
import hashlib,json,re,shutil
from PIL import Image

ROOT=Path(__file__).resolve().parents[1]
result=json.loads((ROOT/'build/hardware/vulkan-os-result.json').read_text())
assert result['hardware_passed'] and result['lock_released']
assert result['screensaver_setting_restored']
assert all(result['firmware'][k] for k in ['upgrade_retained','current_verified','fallback_verified','dashboard_running'])
assert len(result['cycles'])==2
directory=ROOT/result['directory']
cycles=[]
for number,cycle in enumerate(result['cycles'],1):
    log=(directory/f'cycle-{number}-wake.log').read_text()
    slices=re.findall(r'scrsave: (\d+) background slices',log)
    assert len(slices)>=number and int(slices[-1])>0
    assert log.count('PIPES_VK frame 120 ')>=number
    assert 'PIPES_VK initialized 1920x1080; direct GPU scanout' in log
    assert cycle['dashboard_resumed']
    independent=cycle.get('independent_gpu_progress',False)
    if result.get('requires_independent_gpu_progress'):assert independent
    spins=re.findall(r'PIPES_VK independent GPU progress PASS; CPU spins (\d+)',log)
    main_spins=int(spins[-1]) if independent and spins else 0
    if result.get('requires_independent_gpu_progress'):assert main_spins>0
    source=ROOT/cycle['image']
    image=Image.open(source).convert('RGB')
    pixels=getattr(image,'get_flattened_data',image.getdata)()
    colored=sum(max(pixel)-min(pixel)>20 and max(pixel)>40 for pixel in pixels)
    assert colored>1000,'Native screenshot does not contain the rendered Pipes scene'
    cycles.append({'rendered_at_least_frames':120,'background_slices':int(slices[-1]),
                   'gpu_pool_after_kib':cycle['gpu_pool_after_kib'],
                   'dashboard_resumed':True,'screenshot_colored_pixels':colored,
                   'independent_gpu_progress':independent,'main_cpu_spins':main_spins})
assert cycles[0]['gpu_pool_after_kib']==cycles[1]['gpu_pool_after_kib']
best=max(range(len(cycles)),key=lambda n:cycles[n]['screenshot_colored_pixels'])
shutil.copyfile(ROOT/result['cycles'][best]['image'],ROOT/'reports/pipes-vulkan-pi.png')
report={'scope':'Pi native Vulkan Pipes: two real idle/render/background-slice/wake/teardown cycles',
        'started':result['started'],'kernel_sha256':result['kernel_sha256'],
        'fallback_kernel_sha256':result['normal_sha256'],
        'elf_sha256':result['elf_sha256'],'manifest_sha256':result['manifest_sha256'],
        'cycles':cycles,'firmware':result['firmware'],
        'screensaver_setting_restored':True,'lock_released':True,
        'image':'reports/pipes-vulkan-pi.png','image_cycle':best+1,
        'image_sha256':hashlib.sha256((ROOT/'reports/pipes-vulkan-pi.png').read_bytes()).hexdigest(),
        'limits':'Experimental incomplete Vulkan profile; one serial CL engine; dashboard remains pgl'}
(ROOT/'reports/pipes-vulkan-native.json').write_text(json.dumps(report,indent=2)+'\n')
print(json.dumps(report,indent=2))
