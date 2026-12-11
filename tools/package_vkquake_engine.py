"""Stage native vkQuake and a private data-only acceptance fixture.

Does not upload to a store or change the installed Quake package. The test
game uses an already-local, hash-verified shareware PAK; nothing is downloaded.
"""
from pathlib import Path
import argparse,hashlib,json,runpy,shutil,subprocess,sys
ROOT=Path(__file__).resolve().parents[1]
ap=argparse.ArgumentParser();ap.add_argument('--test-pak',type=Path)
# A test version: its own folder, reports, version and minimum SDK, leaving
# the measured build and ports/vkquake/package.json untouched.
ap.add_argument('--out',default='build/vkquake-engine');ap.add_argument('--report',default='reports/vkquake-engine-build.json')
ap.add_argument('--package-report',default='reports/vkquake-engine-package.json')
ap.add_argument('--version',type=int);ap.add_argument('--version-name');ap.add_argument('--sdk-min');ap.add_argument('--jobs',type=int,default=4);args=ap.parse_args()
subprocess.run([sys.executable,str(ROOT/'tools/build_vkquake_engine.py'),'--out',args.out,'--report',args.report,'--jobs',str(args.jobs)],check=True)
sdk=ROOT/'pinstant-sdk';out=ROOT/args.out
report=json.loads((ROOT/args.report).read_text());elf=out/'game.elf'
assert report.get('linked') and report.get('SDK_ELF_check') and hashlib.sha256(elf.read_bytes()).hexdigest()==report['ELF_sha256'],'Build/check the current native engine first'
pin=runpy.run_path(str(sdk/'tools/pin.py'));pkgtools=pin['pinpkg']
project=out/'engine-package';project.mkdir(exist_ok=True)
config=json.loads((ROOT/'ports/vkquake/package.json').read_text())
if args.version:config['manifest']['version']=args.version
if args.version_name:config['manifest']['version_name']=args.version_name
if args.sdk_min:config['sdk_min']=args.sdk_min
shutil.copytree(ROOT/'games/vkquake-platform/media',project/'media',dirs_exist_ok=True)
for source,name in [(ROOT/'vendor/vkquake/LICENSE.txt','vkquake-GPL2.txt'),(ROOT/'vendor/sdl2/LICENSE.txt','SDL2-zlib.txt'),(ROOT/'ports/vkquake/NOTICE','NOTICE')]:shutil.copy2(source,project/name)
(project/'pin.json').write_text(json.dumps(config,indent=2)+'\n')
pin['stage'](str(project),config,str(elf))
package,manifest=pkgtools.build_package(str(project/'build/pkg'),str(out/'dist'))
assert manifest['type']=='engine' and not list((project/'build/pkg').rglob('*.pak'))
print('Private engine package:',package)
packages={'engine':str(package),'engine_elf_sha256':report['ELF_sha256'],'store_published':False}
if args.test_pak:
 pak=args.test_pak.resolve();assert pak.stat().st_size==18689235 and hashlib.md5(pak.read_bytes()).hexdigest()=='5906e5998fc3d896ddaf5e6a62e03abb','Expected unmodified Quake 1.06 shareware PAK'
 test=out/'game-package';(test/'data/id1').mkdir(parents=True,exist_ok=True)
 shutil.copy2(pak,test/'data/id1/pak0.pak')
 shutil.copy2(sdk/'ports/quake/data/id1/SHAREWARE-LICENSE.txt',test/'data/id1/SHAREWARE-LICENSE.txt')
 shutil.copytree(sdk/'ports/quake/media',test/'media',dirs_exist_ok=True)
 config={'sdk_min':'1.0.0-rc12','manifest':{'id':'org.pinstant.quake-shareware-test','title':'Quake (engine acceptance)','version':1,'creator':{'id':'pinstant','name':'Pinstant private testing'},'type':'game','category':'Shooter','requires':{'format':'quake-pak'},'content':['id1/pak0.pak'],'description':'Private data-only Quake shareware fixture for native engine acceptance. Not a store publication.','license':'LicenseRef-Quake-Shareware','age_rating':{'system':'PEGI','value':16}},'build':{'data':[{'from':'data/id1','to':'id1'}]}}
 config['manifest']['version_name']='1.06-native-test'
 (test/'pin.json').write_text(json.dumps(config,indent=2)+'\n');pin['stage'](str(test),config,None)
 package,manifest=pkgtools.build_package(str(test/'build/pkg'),str(out/'dist'))
 assert 'entry' not in manifest and 'sdk_api' not in manifest
 assert not [p for p in (test/'build/pkg').rglob('*') if p.suffix.lower() in ['.exe','.elf','.dll','.com','.bat']]
 packages['test_game']=str(package);print('Private data-only package:',package)
(ROOT/args.package_report).write_text(json.dumps(packages,indent=2)+'\n')
