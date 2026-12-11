"""Validate real Vulkan rendering, shadow visibility, camera and resource lifetime."""
from pathlib import Path
import subprocess,sys,json
from PIL import Image,ImageChops,ImageStat
ROOT=Path(__file__).resolve().parents[1];p=ROOT/'games/vulkan-courtyard';out=ROOT/'build/courtyard'
subprocess.run([sys.executable,str(ROOT/'tools/build_courtyard.py'),'--prepare-only'],check=True)
exe=out/('host.exe' if sys.platform=='win32' else 'host')
cmd=['clang','-std=c11','-D_CRT_SECURE_NO_WARNINGS','-O2','-Wall','-Wextra','-Wno-missing-braces','-Wno-misleading-indentation','-I'+str(ROOT/'pinstant-sdk/include'),'-I'+str(p/'src'),str(ROOT/'graphics/host/courtyard_test.c'),*[str(p/'src'/s) for s in ['renderer.c','geometry.c','hud.c','court_vk.c']],'-o',str(exe)]
if sys.platform!='win32':cmd+=['-ldl','-lm']
subprocess.run(cmd,check=True)
r=subprocess.run([str(exe)],cwd=ROOT,text=True,capture_output=True,timeout=120);(out/'host.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr);r.check_returncode()
images={}
for name in ['shadows','unshadowed','orbit','clean']:
    image=Image.open(out/(name+'.ppm')).convert('RGB');image.save(out/(name+'.png'));images[name]=image
shadow_difference=ImageStat.Stat(ImageChops.difference(images['shadows'].crop((0,80,960,460)),images['unshadowed'].crop((0,80,960,460)))).mean
camera_difference=ImageStat.Stat(ImageChops.difference(images['shadows'],images['orbit'])).mean
assert sum(shadow_difference)>1,'Shadow toggle has no measurable effect'
assert sum(camera_difference)>12,'Camera/light movement has no measurable effect'
assert sum(ImageStat.Stat(images['shadows']).stddev)>35,'Scene is empty or flat'
assert 'frames=20 validation_errors=0' in r.stdout
report={'scope':__doc__,'frames':20,'validation_errors':0,'shadow_difference_rgb':shadow_difference,'camera_difference_rgb':camera_difference,'upstream_commit':'4415c09b08f3042d12c018944cc6641e1cca07d3','native_scanout':'requires separate Pi acceptance'}
(ROOT/'reports/courtyard-host.json').write_text(json.dumps(report,indent=2)+'\n');print('Courtyard GPU image and lifecycle checks PASS')
