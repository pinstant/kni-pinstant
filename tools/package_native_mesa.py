"""Package the checked native ELF as the private boot-probe game (not store)."""
from pathlib import Path
import subprocess,sys,importlib.util,json,shutil,argparse
parser=argparse.ArgumentParser();parser.add_argument('--version',type=int,default=6)
options=parser.parse_args()
ROOT=Path(__file__).resolve().parents[1];SDK=ROOT/'pinstant-sdk';OUT=ROOT/'build/native-mesa'
elf=OUT/'game.elf'
subprocess.run([sys.executable,str(SDK/'tools/pin.py'),'check',str(elf)],check=True)
spec=importlib.util.spec_from_file_location('native_mesa_pin',SDK/'tools/pin.py')
pin=importlib.util.module_from_spec(spec);spec.loader.exec_module(pin)
project=json.loads((ROOT/'pin.json').read_text())
project['manifest'].update(id='org.pinstant.native-thread-probe',title='Native Vulkan Probe',
    type='game',version=options.version,version_name=f'0.{options.version}-native-vulkan',suspend='none',
    description='Private native Mesa driver bring-up. Experimental incomplete Vulkan profile. No store release.')
project['build']={'media_dir':str(ROOT/'media'),'libs':[],
    'licenses':['LICENSE','MESA-LICENSE.rst'],'abi_min_minor':0}
shutil.copyfile(ROOT/'LICENSE',OUT/'LICENSE')
shutil.copyfile(ROOT/'vendor/mesa/docs/license.rst',OUT/'MESA-LICENSE.rst')
pin.stage(str(OUT),project,str(elf))
package,_=pin.pinpkg.build_package(str(OUT/'build/pkg'),str(ROOT/'dist'))
print('Private native Vulkan diagnostic:',package)
