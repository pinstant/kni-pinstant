"""Exercise the port's real Vulkan pipeline with validation and GPU readback.

Host fixture replaces only OS input and native WSI; its ordinary optimal images
end in GENERAL. Real native PRESENT layout, scanout and lifecycle need Pi proof.
"""
from pathlib import Path
import subprocess,sys,json,struct
ROOT=Path(__file__).resolve().parents[1];p=ROOT/'games/arfminesweeper';out=ROOT/'build/arfminesweeper'
subprocess.run([sys.executable,str(ROOT/'tools/build_mines_vulkan.py'),'--prepare-only'],check=True)
rules=out/('rules.exe' if sys.platform=='win32' else 'rules')
subprocess.run(['clang','-std=c11','-O2','-I'+str(out/'upstream/common'),
 str(ROOT/'graphics/host/mines_game_test.c'),str(out/'upstream/common/game.c'),'-o',str(rules)],check=True)
subprocess.run([str(rules)],check=True)
exe=out/('host.exe' if sys.platform=='win32' else 'host')
cmd=['clang','-std=c11','-O2','-D_CRT_SECURE_NO_WARNINGS',
 '-I'+str(ROOT/'pinstant-sdk/include'),'-I'+str(p/'include'),'-I'+str(p/'src'),
 '-I'+str(out/'upstream'),'-I'+str(out/'upstream/common'),str(ROOT/'graphics/host/mines_test.c'),
 *[str(s) for s in sorted((p/'src').glob('*.c'))],str(out/'upstream/common/game.c'),
 str(out/'upstream/main_src/frontends/vk/vk.c'),'-o',str(exe)]
if sys.platform!='win32':cmd+=['-ldl','-lm']
subprocess.run(cmd,check=True)
cache=out/'vulkan-pipeline-cache.bin';cache.unlink(missing_ok=True)
cache_checks=[]
for mode in ['cold','warm','corrupt','stale-device','oversized']:
    if mode=='corrupt':
        data=bytearray(cache.read_bytes());data[-1]^=1;cache.write_bytes(data)
    if mode=='stale-device':
        data=bytearray(cache.read_bytes());data[32]^=1;checksum=2166136261
        for byte in data[16:]:checksum=((checksum^byte)*16777619)&0xffffffff
        struct.pack_into('<I',data,12,checksum);cache.write_bytes(data)
    if mode=='oversized':cache.write_bytes(bytes(2*1024*1024+17))
    r=subprocess.run([str(exe)],cwd=ROOT,text=True,capture_output=True,timeout=90)
    (out/f'host-{mode}.log').write_text(r.stdout+'\n'+r.stderr);r.check_returncode()
    assert ('MINES cache loaded' if mode=='warm' else 'MINES cache empty') in r.stdout
    assert 'MINES cache saved' in r.stdout
    cache_checks.append(mode)
(out/'host.log').write_text(r.stdout+'\n'+r.stderr);print(r.stdout);print(r.stderr)
from PIL import Image
for image in out.glob('host-*.ppm'):Image.open(image).save(image.with_suffix('.png'))
(ROOT/'reports/mines-vulkan-host.json').write_text(json.dumps({'scope':__doc__.strip(),
 'result':r.stdout.strip().splitlines()[-1],'log':'build/arfminesweeper/host.log',
 'checks':['reveal','flag and unflag','pause and resume','all three sizes','restart','win','loss','GPU readback'],
 'cache_checks':cache_checks,'total_gpu_frames':105*len(cache_checks)},indent=2)+'\n')
